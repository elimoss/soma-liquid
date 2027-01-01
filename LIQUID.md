# Soma Liquid: solver design and implementation

This document is intended for developers who modify the particle liquid of `USomaFluidComponent`. The sections cover the numerical method, the compute shader implementation, the optimisations with measurements, the rejected approaches and the tests required after a change. [AGENTS.md](AGENTS.md) documents the API and the cost of the plugin. The first version of this document dates from 24 December 2026, when the current solver replaced an earlier one.

Some measurements refer to levels and characters of test projects. The plugin does not contain the levels and characters.

## Design principle

Each term of the solver represents a term of the equations of motion with a physical parameter, for example a viscosity in cm²/s, a surface tension or gravity. The solver does not classify liquid as drops, streams, strands or films, and no force depends on such a classification. Behaviour that the equations do not reproduce is documented as a known fault. The only exception is the empirical term `StrandsShut` for elastic liquids, see [One step](#one-step).

An earlier version contained additional rules: threads drawn over the particles, an artificial adhesion force and time steps extended to the length of a frame. The current solver contains none of the additional rules. Honey strands, coatings, splashes and the level of a liquid at rest result from the terms described in this document.

Two parts of the plugin are independent of the physical model: the rendering of the liquid (thin layers, films, colours) and the numerical tolerances (termination criteria of the linear solvers, criteria for the exclusion of resting particles, length of a substep).

## Source files

| File | Content |
|---|---|
| `Source/SomaLiquid/Private/SomaFluidSolver.cpp/.h` | The method on the processor: the reference. Free particles, neighbours found again every step. |
| `Shaders/Private/SomaFluidStep.usf`, `SomaFluidCommon.ush`, `SomaFluidSolids.ush` | The same step as compute shaders. |
| `Source/SomaLiquid/Public/SomaFluidPull.h`, `Shaders/Private/SomaFluidPull.ush` | What draws some of it to a place besides its weight (a creature made of liquid); its processor's version is in `SomaFluidSolver.cpp`. |
| `Shaders/Private/SomaFluidPush.ush` | What each part of a body is pushed with, on the chip (`Leans` and `PushesBack` of the solver). |
| `Shaders/Private/SomaFluidStrands.ush` | What springs back (cheese, a stringy slime, a skin), on the chip: `StrandsGo` and `StrandsSlide` of the solver, and what they add to `Shears`. |
| `Shaders/Private/SomaLiquidLamps.ush` | The light of lamps that comes through what hangs or flies in the air, and the lamps that a clear drop shows, for the liquid's own material ("The engine lights the inside of its water" and "A clear drop is a lens" below) |
| `Shaders/Private/SomaLiquidMist.ush` | The fog between the liquid and what is seen through it, for the same material ("The engine draws its water before its fog" below) |
| `Shaders/Private/SomaFluidShape.usf`, `SomaFluidSkin.usf` | What is drawn, on the chip: layers and blobs, then the skin. |
| `Shaders/Private/SomaWetMap.usf` | The film a liquid leaves, painted into a map over a mesh's texture space. |
| `Source/SomaLiquidShaders/` | The module that owns the shaders (`SomaFluidGpu`, `SomaWetMapGpu`). It loads at PostConfigInit and must not depend on Engine. |
| `Source/SomaLiquid/Private/SomaFluidOnChip.cpp` | Hands a frame's steps to the chip and takes back what they leave. |
| `Source/SomaLiquid/Private/SomaFluidComponent.cpp` | The component: what is solid, spouts, marks on skin, grip, sticking, eyes, the tick's order. |
| `Source/SomaLiquid/Private/SomaFluidSkins.cpp/.h` | Bodies' skins and what they wear, to the liquid: which parts of them it may come to, told by their bones, and the points of those. |
| `Source/SomaLiquid/Private/SomaFluidRoom.cpp/.h` | The room round the drops, in blocks of a centimetre or a few. What does not come into it is nothing to the liquid. |
| `Source/SomaLiquid/Private/SomaSkinRuns.cpp/.h` | About where each part of a skinned mesh is, by its bones alone. |
| `Source/SomaLiquid/Private/SomaSplashSheet.h`, `SomaSplashComponent.cpp` | What is struck out of a pool by whoever goes in or leaps out ("What is struck out of a pool"). |
| `Source/SomaLiquid/Private/SomaFluidPushes.cpp/.h` | What the liquid pushes with, handed to bodies, to things and to whoever listens. |
| `Source/SomaLiquid/Private/SomaFluidSurface.cpp/.h` | The skin on the processor (surface nets on blocks of 8 by 8 by 8 cells). |
| `Source/SomaLiquid/Private/SomaWetMap.*`, `SomaWetCoat.*`, `SomaOwnMesh.*` | The film map, the coat's materials, a head posed by itself. |
| `Source/SomaLiquid/Private/SomaWetSeams.*` | The check of the film where two meshes of somebody meet (`soma.FluidFilmSeams`). |
| `Source/SomaLiquidEditor/Private/SomaLiquidLooksCommandlet.cpp` | Makes the liquid materials, and the picture of frost that the rime reads (`-run=SomaLiquidLooks`, or `python3 Tools/try.py looks`). |
| `Source/SomaLiquidLab/` | The bare room with the scenes that README.md shows (`python3 Tools/try.py film`); of the plugin it uses only what a game does. |

**The processor's solver and the shaders are one method written twice.** A change goes into both, and
`soma.FluidGpuCheck` has to say they still agree (below).

## One step

`Substep` in `SomaFluidSolver.cpp`; the same order in `SomaFluidStep.usf`:

1. Neighbours (a hash grid; particles are kept sorted by place, Morton order, in patches of 128). A particle keeps `MostNear`
   (40) at the most; at rest 18 or 19 lie round it. Of more, lots are drawn for the pairs, the same from either side and the sooner the more
   the two count for each other (`SomaFluidLot`), and as many are kept as there is room for: a pair is in both lists or in neither.
   (The lots go by the numbers the particles have on the chip, `PlaceOf` on the processor, so that the two draw the same.)
2. What is bare (which side of a particle is open to the air: only directions with neither liquid nor solid).
3. Speeds with gravity added, and with it what pulls on the liquid besides, if anything does (`Pulls`); surface tension.
4. `PressSets(Dt)` (begins with `FindAirWays()`: which particles lie at the surface); where any of the liquid springs back, how its strands have been turned and drawn out (`StrandsGo(Dt)`); then
   **`Presses(Dt, true)`**: the pressure for the speeds with gravity added.
5. `Shears(Dt)`: viscosity, and what the strands pull with, implicit, by conjugate gradients. (What a particle's own speed does to what is
   asked of it, a 3 by 3, is turned round by the powers of what holds it whichever way: `SomaFluidTurned`, `SymTurnedWith`. None of those can
   come out below nothing.)
6. **`Presses(Dt, false)`**: the pressure again for the evened speeds; here the volume is mended and gaps inside
   are closed.
7. The walk: each particle moved in bits, so that a fast one does not pass through a thin solid. What lies on a solid that
   moves is taken along by it here, an even share of the frame's way each step (`CarriedOn`). A bit is as long as a particle is
   wide, and the last hair of a way, up to a hundredth of that, goes with the bit before it. (Until 2026-12-25 it was left out: a
   hair in each step, from whatever went just over a whole number of widths in one. So a stream was braked to that number for as long as gravity and the
   air didn't take it past: to 360 cm/s or twice or three times that with particles of 3 cm at 120 steps a second. A jet as thick as an
   arm closed up there and swayed behind it: 40 litres a second at 10.5 m/s, half of it within 2.5 cm of its middle at 10 m, 19 at 14 and 66 at 16. Now it is 2 at 16.)
8. Neighbours again; crowding, pushing apart, keeping out of solids; `Spreads(Dt)` (re-spreading, and the limits for how a particle moves relative to its
   neighbours: "Deep water in long steps"); the speed; how the strands were
   drawn out along what is solid (`StrandsSlide(Dt)`).
9. Where somebody is to be told of it: what each solid was pushed with (`Leans(Solids)`, `PushesBack(Dt)`). Nothing in
   the steps goes by this.

**The pressure is solved twice a step, and that is settled.** Before the viscosity it stops gravity from loading
the viscous solve (honey crept up a tank's walls without it); after it, it gives a divergence-free result. Each of
the two solves keeps its own pressure and its own drive from step to step (a warm start), and begins a little ahead of
where that left off ("Nothing late", below).

### The terms, as the code names them

- **Pressure.** Right side `PressLeft = (Goes_i * PressRound_i) * Dt - Leaves`, with
  `Leaves = (bWeight ? 0 : PressMends_i) + sum 0.5 * Sides / Length * ((v_j - v_i) . Off)
  + sum_w Through * (((v_i - v_w) . Faces) + (bWeight ? 0 : PressShuts))`.
  Conjugate gradients with `PressOwn` on the diagonal, begun from where the pressure is going (the next point), 60 rounds at
  the most (`USomaFluidComponent::MostPressRounds`). Then `Does = -PressAir_i * p_i - sum Off * Sides * (p_j - p_i) / (Length * max(Length, 0.5 * Own))
  - sum_w Faces * Straight * (...)` and `Shift = PressBack * Does`.
  Weights: `With = Sides(q^2) = max(1 - q^4, 0)`, weight `With / max(Length, 0.5 * Own)`, `Length = max(|Off|, 1e-4)`,
  nothing for a pair of which either is still in a spout's pipe. 32 ways out. `Whole = 11`.
  What the air has of a particle's sides (`Air`, of which `PressAir` comes) is what is wanting of a full round, and never less than
  nothing, however much more than a full round lies about it.
  `PressOpen` (0 to 1) says how far a particle is exposed to the air, whose pressure is zero. It follows from the number of the 32 directions
  that neither a neighbour nor a solid closes (`AirWays`, first number; `FindAirWays`). All particles within reach close directions, also where
  there are more than the 40 that a particle's list has room for (`NearWays`). An open direction counts as air only near the liquid's surface.
  The second number of `AirWays` says whether the particle itself lies there: 1 if a fifth or more of its directions are open, 0 below a tenth,
  as a share of the directions that the solids leave free (at least 4). `PressOpen = SmoothStep(0.02, 0.1, open / 32 * max(own second number,
  SmoothStep(0.05, 0.15, second number of the neighbours, averaged by With)))`. A particle deep inside the liquid that counted as exposed would be a
  hole into which the pressure round it drives the liquid ("Deep water in long steps").
  The pressure may be negative: that is what holds liquid together (cohesion), as hard as it resists being pressed.
- **Nothing late** (since 2026-12-24). A push that reaches the water a time T after what called for it feeds a swing: a wave
  that goes round at w radians a second grows by w^2 T / 2 of itself a second, wherever T comes from. That is why water that
  stood in something began to rock by itself and never stopped. T was 4 to 5 ms, hardly less with shorter steps, and had two
  causes:
  - *The rounds end when the pressure is nearly right*, so what they leave lies a little toward what they began from, which
    was the last step's. They begin from where it is going now: `Has = Is + clamp(0.5 * (Is - Lately), -Most, Most)`. `Is` is
    what the last step ended with, times this step's length over that one's (`Longer`: a pressure in here is what it does over
    a whole step, and frames are not all as long). `Lately` goes a third of the way to `Is` in each step (`PressedLately`,
    `PressedFirstLately`; on the chip the fourth numbers of `PressDrive`, which nothing used). `Most = 0.5 * Own * g * Dt`, the
    weight of half a particle's width: a blow's pressure leaps up and down again and is not to be followed.
  - *The surface was where the last step had left it*, so what a wave heaps up weighed a step late. The air begins now where a
    particle's surface will be at the end of the step: `AirFrom = 0.5 * Own + clamp(Rises * Dt, -0.02 * Own, 0.02 * Own)` in
    `PressOwn` and `PressAir`, with `Rises` how fast it went toward its open side in the last step. The bound is small on
    purpose: it is enough to calm a pool, and waves that move faster than that (0.6 cm/s at 5 mm and 60 steps a second) are
    left what they had.

  What it came to, by the processor's version: of 20 pools of water (0.8 to 5 cm deep, 12 to 60 cm long, particles of 4 to
  10 mm, tipped by 0.6 degrees for the first half second) ten swung by 3 to 11 cm/s after six seconds, most of them more and more.
  Now it is 0.04 to 1.2, and 2.7 and falling in the hardest of them: 2.9 cm deep at 5 mm and one step a frame. That one
  began to swing out of rest as well, 6 to 10 cm/s after 14 s, and has 0.2 to 0.4 now. So at 30, 55, 72 and 120 frames a
  second, and with frames uneven by 40%. A pool that swung takes fewer rounds for it (that one 7.0 a step and not 8.4, one of 8 mm 2.7
  and not 5.7). Where nothing swung a step takes up to a tenth more, in most deep pools and splashes. How far a splash goes, strings
  of honey and glue, a coat on a limb that swings and what an orb pushes with came out as they had. Its price is under
  "Known faults": small ripples.
- **Shut in between two solids** (since 2026-12-25). A body on the floor it has fallen on, a foot on glue, two legs that pass: they
  come together whatever the liquid between them does. Two things went wrong there, once in some ten times that a creature made of liquid drew itself round somebody:
  - *No way out.* A few particles in such a slit with none of their 32 ways open are a closed pocket: every row of theirs in the
    pressure's equations adds up to nothing, and what the solids press in cannot be let out, so there is no answer. The rounds that look
    for one share their two sums over all the liquid there is. What cannot be mended stays in the one, the other goes to nothing, and
    each round went further than the last, for every particle: pressures up to 10^11, and liquid at hundreds of metres a second. A puddle
    six metres off that nothing touched was thrown about in 8 of 16 trials.
  - *Next to none beside it.* Along a slit a particle with no other next to it has nearly nothing in its matrix, so `PressBack` was
    up to 800 along there, and solids that press on it a little askew shot it off like a pip, at 15 to 40 m/s.

  A slit that narrow is finer than its particles, and what they stand for can still run out along it, slowly. So for how far a
  particle is shut in, `Slit = max(-(Faces_a . Faces_b) * N_a * N_b)` over each two of its solids with `N = Counts * clamp(2 - 2 * Taken, 0, 1)`
  (0: nothing faces anything; 1: both right at it), `PressOwn` gets `0.05 * Slit * Whole / Own` more, and its matrix `0.05 * Slit * Whole` along
  each axis before it is turned round (`SomaFluidSlitGives`, `SLIT_GIVES`). And no speed is more than `TopSpeed` once the pressure has been laid on.
  Where no two solids face each other nothing has changed, to the last bit.

  What it came to, by the processor's version: 11 litres of a thick liquid that is drawn together round ten rods which lie on a floor and shake as a body does
  that has just fallen, hard. Drops of over 100 m/s in 12 of 120 falls (2 cm, 60 frames a second), 29 of 80 (2 cm, 30), 23 of 24 (1.4 cm, 30) and
  12 of 16 (1.4 cm, 15): none in any of them now, and the fastest go 5 to 13 m/s, which is what the rods shake at. A dish that a lid closes takes 6 rounds
  a step and not 13, for a pocket was never done. What is in a slit lies a little closer (the most crowded hundredth 1.20 for 1.13). `hands`, `lift`,
  `plates`, `splash`, `against`, `limb`, `tray` and `pour` with water, slime and honey came out as they had, and chip and processor are 3e-6 cm apart
  at the most under the lid (0.02 and 0.2 with either piece left out of the shader).
- **Shut in, in any other way** (since 2026-12-25, later the same day). The same runaway came back with no slit about: in a level whose stairs are boxes, a
  creature's prints were poured into the inside of a step, up to 13 cm deep, and the loose liquid of the whole level was thrown about in one step of the sums,
  in 9 plays of 10. Two things keep it from happening, the first where it came from, the second whatever a lump is shut in by:
  - *What a solid has swallowed lies at its surface.* `Truly = max(Distance, 0) / Far` in `PressSets` and `SetOutCS`. Taken as deep in as it was, a particle more than
    1.0 to 1.2 cm deep (at 6.3 mm) had all 32 ways shut, a lump of such ones was a closed pocket, and the equations had no answer. The step itself puts them at the
    surface, so that is where they are taken to be. For what is less deep, only its ways along the surface are a little more open than they were.
  - *Steady steps* (`FSomaFluidSolver::LeastDoes`, `Evens`; `RoundOf` on the chip). Each round knows how little has come of its way for its length:
    `Under / (Long * Has)`, with `Long = 1 + Keeps * Long`. In ordinary liquid it was never under 0.003 (pools of 7 to 26 cm, a dam that breaks, honey), and in a pool a metre
    deep never under 0.001. Beside a closed pocket it is under that after five rounds and goes on falling, long before anything is thrown. From there on the
    rounds go in steps fixed beforehand (Chebyshev's, for all between 0.01 and 2: more than 2 the equations never have, as `PressOwn` is never less than
    the sum of `With`), which do not hang on sums over all the liquid. Only for the pressure; the viscosity's equations always have an answer. A round is two places in
    `Rounds` on the chip for it. As long as something is shut in, all the rounds there are get used. `soma.FluidTrace 1` says how often it was
    ("times some of it was shut in with no way out"), and `soma.FluidGpuCheck` how many of a step's two solves went so, here and there.

  What it came to, by the processor's version, water of 6.3 mm at 60 frames a second: a pool of 5,808 particles beside a step that a lump was put into lost 2,590 of them, and
  lies as still as without it now. A small tank, full and shut, whose lid presses at 5 cm/s threw its liquid out at 1,645 cm/s; now it goes at 16 and none gets out. A
  dam that breaks beside such a tank (11,552 particles) lost 3,168, and runs as without it now. Pools, dams and honey with nothing shut in are the same to the last bit. In
  that level, on the chip: 4 plays and 11,589 checked steps with no pressure over 166 cm, where it had been thousands of millions; and with the first mend taken
  out again for a test, prints were shut in twice in two plays and nothing was thrown, by the chip and the processor alike.
- **Walls** (`FSomaFluidWall(X)`, K = 1 / 0.6^3): `Through = pi K (4/21 - 0.8 X^2 + 2/3 X^3 - 2/35 X^7)`,
  `Lies = 2 pi K (4/21 - X/3 + X^3/6 - X^7/42)`, `Straight = 2 pi/3 K (4/21 - X^3/12 + X^3 ln X - 3/28 X^7)`.
  `SomaFluidOpenSide = 1.985`, `SomaFluidOpenRound = 9.26`, `SomaFluidStripFlat = 0.326`.
- **Closing gaps and mending volume:** `Truly = max(Distance, 0) / Far`; `Taken = Truly <= 0.3 ? Truly : 0.3 + (Truly - 0.3) * max(Between,
  SmoothStep(0.6, 0.85, Truly))`; `PressShuts = (Truly - Taken) * Far * (0.2 / Dt) * clamp((1.05 - Crowded_i) * 5)`.
  A fifth of the volume error is mended a step.
- **Viscosity along the line between two particles:** `Line = 2 Vi Vj / (Vi + Vj) * min(0.5 (Si + Sj) Sides(q^2),
  3 Dt / Squared) / Squared`, `Every = Across + 0.03 / RestCrowd * Counts(q^2)`. Between two different liquids the
  harmonic mean of their viscosities. The solve starts from `Evened = Speed + Sheared.GetClampedToMaxSize(1.1 g Dt)`.
- **What springs back** (`Springs` and the four numbers with it, since 2026-12-24; experimental): the stress of long strands in the
  liquid, beside that of its viscosity. As the liquid goes they are turned with it and drawn out by it, pull along the way they
  are drawn, and in time let go and take hold anew where they are then. (Green and Tobolsky 1946; that they go taut near their
  full length and let go the sooner, Peterlin 1966 and Bird, Dotson and Johnson 1980: FENE-P.) Threads, how even they stay, how they
  snap back when they part, all come of that. Each particle keeps how far the strands at it are drawn out and which way (`Drawn`, six
  numbers: the mean of each strand's way times itself, against its length at rest, less one), how much of them holds (`Hold`), how far
  it has strayed from where those round it would have it (`Strayed`), and how fast it really went in the last step (`Ran`).
  - `StrandsGo`: where the neighbours lay a step ago and where they lie now give, by least squares, a turn and what is left as a
    stretch, `F`, which is made to keep the volume. (In a string nothing says how the liquid went across it. There `F` is the turn
    alone, or a string would be drawn out by swinging.) `C = F C F'`, then `C - 1` shrinks by `1 / (1 + Dt Taut / Remembers)`, with
    `Taut = 1 / max(1 - (tr C - 3) / Stretches^2, 1/5)`. Beyond `Tears` they break within some 2 ms; what `Knits` takes hold undrawn.
  - In `Shears`, for two that both hold strands: `Ties = Shares / Dt * 2 Si Sj / (Si + Sj)`, where `S = Springs * Hold * Taut / (1 + Dt /
    Remembers)` and `Shares` is the viscosity's own `min(...)`, so that so much liquid pulls as hard as it really would whatever its
    shape. The two pull with that times how far they are drawn along the line between them, and for the step's end hold each other
    by `Ties * Dt^2`, in one set of equations with the viscosity: by itself a skin of `Springs` 150,000 would want steps of half a
    millisecond. **All of it is the same for both, the other way round.** (With one's own turn in place of half of both,
    torn-off bits took off at 8 to 22 m/s.)
  - At a solid they hold on as to the liquid that would be there if it were liquid, as far as it `Clings` (`StrandsAtSolid`,
    `StrandsSlide`; the factor of root three is that of the viscosity's hold there).
  - **One term is fitted and not derived, and it is kept on purpose: `StrandsShut`** (1). Where the others lie loosely round
    a particle for how open it lies (`StrandLoose`), the gaps between it and them are drawn shut, by up to four times what its strands
    pull with (`StrandShuts`). It stands for the air, which presses on a string from all sides and lets nothing open up inside it as it
    thins; the solver's own pressure doesn't do that for particles that lie open. Without it a string out of a pool of cheese gets 4 cm
    long and not 14. It works across gaps only, from nothing where two lie 0.9 of a particle's width apart to all of it at 1.2, and
    0.85 of it goes by how far the strands are drawn along that gap, 0.15 by how far they are drawn at all; and it is worked out for the
    step's end like the rest of what they do. (Before 2026-12-25 it drew every way alike, across a gap or not. That held on harder also to
    what was pushed together, and so fed itself: a jet two particles thick was drawn into a thread, which counted as drawn further, until
    it tore after 8 m and bits of it went off at 5 m/s. Now, of 36 jets of 2.5 to 7.5 litres a second at 10 to 14 m/s, with particles of
    14 to 16 mm, every one flies 10 m in one piece, all but one 12 m and 30 of them 16; and 20 to 40 litres a second, with particles of
    26 to 30 mm, 16 m. A jet thinner than a particle, 1.9 litres a second here, comes apart into beads from 8 to 14 m on. All of it by the way drawn, and a thin sheet between two boards parts
    at 8 cm and not at 10.)
  - With no liquid of `Springs` over 0 none of it is kept (`SeesStrands`), no pass of it runs (`bStrands`), and every other liquid is
    the same to the last bit, in both versions.

  Against the books: the end of a hanging bar of jelly comes down 0.29 cm (0.305) at a stiffness of 19,600 and 0.52 (0.65) at 9,800;
  a ball of it wobbles 4.29 times a second (4.48); of the pull of something drawn out, held and let go of for 1.8 s at `Remembers`
  0.5, 0.027 is left (0.027). How far cheese is drawn out in one piece against honey, with particles of 4 mm at 60 frames a second,
  mean of twelve packings: between two fists 22 cm (7), by a fist out of a pool 14 (9), between two boards 24 (6). At 5 mm 22, 13 and 19,
  at 6 mm 18, 14 and 16. Half or twice of any of its numbers still draws strings; `Remembers` is the one to turn for longer ones.
- **Surface tension** (`Coheres`; 1 is 109 cm3/s2), solved for the step's end (after Hysing 2006), which is what
  keeps a drop of water at rest from shaking itself apart. Only in the second sense of the word "open": along
  directions with neither liquid nor solid.
- **A pull** (`FSomaFluidPull::On`, since 2026-12-24): a force from outside, as weight is, toward the rod a particle is
  nearest to, measured by how wide that rod is. `Stiff = min(2 Worth / Wide^2, Most / |Off|)`, solved for the step's end so that
  a hard one does not throw liquid past: `v = Goes + (v - Goes - Carries g Dt - Stiff Dt Off) / (1 + Drag Dt + Stiff Dt^2)`, and
  over the last third of its reach (`Loses` widths) less and less of it. The rods go evenly to where they are at the frame's end
  (`PullsFrom`). The solver knows nothing of what is made with it.
- **A pull toward the middle of what it holds** (`FSomaFluidPull::bToItsMiddle`, since 2026-12-25): what a skin does that is round some liquid, told by the simplest force
  that does it. As each step begins the middle `M` of all it holds is summed, and how all of it goes together, its weight in it (`G`). Then `v = G + (v - G - Stiff Dt (x - M)) / (1 + Stiff Dt^2)`, with `Stiff = 2 Worth / Wide^2`,
  for the step's end as with the others. It is the same for every particle, so the changes add up to nothing: it holds the liquid together and moves it nowhere. The middle has to be the step's own: told from outside, a
  frame late, it drove a blob about by its own pull at 30 frames a second, or pressed it flat. (On the chip it is a pass of its own, `MiddlesCS`, only where there is such a pull. It sums in whole numbers, places and speeds from the pull's
  rod, as finely as 32 bits hold them for so many particles: 1/1024 cm for 20,000 of them in a blob of a litre; so the sums are the same in whatever order they come.) A blob of radius `R` when round has `Worth = 2 Tight g R`, so `Stiff = 4 Tight g / R`: with `Tight` 1 its edge is drawn in four times as hard
  as its weight draws it down. What it looks like at rest can be reckoned: weight and such a pull together are a pull toward a point `g / Stiff` under the middle, so its surface is a plain ball about that point, cut off by the
  floor. In radii, with `a = 1 / (4 Tight)`, `c` how high that point is over the floor and `r` the ball: `(r^2 - c^2)^2 = 16 a / 3` and `2 r^3 / 3 + r^2 c - c^3 / 3 = 4 / 3` (`Tight` 1: `r` 1.12, `c` 0.32, so 1.44 high and 2.14
  wide, its middle 0.57 up; 0.25: 1.01 high and 3.04 wide). The solver's own lies within 2 mm of that at its sides and 3 to 5 mm lower at its top (half a litre to one, 4 to 8 mm). When a blob bursts is no matter of the solver's: `USomaBlobComponent`
  lets go of it once something solid is nearer to its middle than its skin bears.
- **At a solid:** a particle on a solid stands for a film and goes as the solid goes (no slip); `Clings` holds at
  the edge of what is wetted (`Holds * min(2 Clings, 1) * Bare...`), across a small gap; suction along a bent solid;
  `Rubs` brakes fast thin liquid by the square of its speed; `Stays` says how much stays where it lands; `Drags`
  and `Pins` are as they were (a wetted patch's edge, and what a lone drop needs before it runs). `Wets` is
  drawing only.
- **On a solid that moves** (`Carried`, `CarriedOn`, set once a frame in `Step`): a solid is known where it is at the frame's
  end, and how each place of it got there. What lies on it is taken along by the place under it, an even share of that way each
  step: `LeftFrom` and `LeftTo` say how much of it is left when the step begins and when it ends. Next to the rest of the liquid
  a particle is where it is; to the solids, which stand where the frame ends from its first step on, it is ahead of that by what
  is left of its way with them. (Since 2026-12-24. Before, it was put there all at once ahead of the steps, and lay for the rest
  of them that far from the liquid next to it that is not taken along: at 15 cm/s over half a particle's width. "Tried and
  thrown out" has what that did.)
  What is under a particle is looked for only where something goes: of what lay on nothing that moved, and has nothing round
  it that does (the boxes of the skins, meshes and shapes that go anywhere in this frame), nothing is asked. Most liquid lies
  on a floor, and with 19,000 particles in a furnished room the asking alone took 25 ms of the game's thread.
  Nor is anything asked where the place is known: a point of a skin has the same number in every frame, and since 2026-12-26 so has each corner of what is
  drawn (a cloth, a cover) and each place between its corners (`FSomaFluidDrawn::PlaceOf`, `FSomaFluidSolids::FCloud::PointOf`). A particle goes with the very
  one that it lay on, if that is drawn where it would be by now. What has other corners or triangles than a frame ago has other numbers for all its places, and
  what has been read anew for those between its corners: the particles there are looked for once, as all of them were in every frame. `fluids t=` counts both.
  (Somebody falls into a pool in a cover that draws closer meanwhile, 10,000 particles, 8,700 of them on the cover: `Step` took 4.2 ms of the game's thread in the
  heaviest second and takes 2.2. Of what lay on something 87 in 100 go with their own place now, where it was 40. As many stay on a cover that somebody stands, falls and hops in, on
  one that widens again, and on a cloth that comes down on somebody, and no more get beneath.)
- **Which solids a particle is at** (`FSomaFluidSolids::Sort`, once a frame): a skin's points and a mesh's triangles lie in cells of
  their own, and so do the shapes (balls, boxes, rods, hulls: a furnished room has hundreds), `FShapeCells`: the room where the
  liquid is in cells of 20 cm or more, 32,768 at the most, and for each the numbers of the shapes that reach into it, the lowest
  first. So what comes out is to the bit what going through all of them gives. A shape reaches as far as it does (its `Bounds`, which
  whoever makes it says) and one hop of the fastest particle more (`LongestHop`): what has gone right through something thin in one
  hop is found by where it was. (Until 2026-12-24 each question went through every shape, by cubes round their longest diagonals. An
  orb of 8,000 particles flies at 13 m/s, and so asks 21 times a step; over a puddle in a furnished room, with 311 shapes
  about, that was 105 million questions a frame: "walk" alone took the chip 114 ms. Now it takes 3.4, and where 20,000 particles only lie
  there, 0.6 in place of 4.)
  The triangles of a mesh that is solid as it is drawn (`FSurface::Sort`) lie in some thirty cells to a triangle, 500,000 at the most, each only in those that its plane goes
  through; and of a triangle its plane is asked first: from further off that than what has been found already, on the same side as before, it is neither the nearest nor gone
  through, and its corners are not read. Of two as near the one with the lower number is it, so nothing goes by the cells. A mesh that moves is sorted anew in each frame, into
  four cells to a triangle. (Until 2026-12-25 a cell was a quarter as wide as its longest edges: one of a flight of ten steps held up to 24 triangles, and a jet's liquid that ran down it
  took the chip twice as long there as on a floor.)
- **Whereabouts it looks for solids** (`FSomaFluidWhere` in `SomaFluidComponent.cpp`, once a frame): cubes of half a metre that say where any liquid
  is, or is about to be (a spout's stream, an orb). A mesh, a skin, a body or a shape counts as solid to it only if some is near its box, and of a
  mesh only the triangles in cubes that have some near them. (Of somebody whom it is near, half a metre is most of them: their skin, what they wear
  and a cloth that is drawn on them are looked at more closely, "Skins and clothes only where a drop may come to them" below.) Until 2026-12-24 one box round all of
  the liquid said it: with a puddle in each of two rooms it held both rooms, all that stands in them and between them, and whoever stood there had their
  skin worked out for the liquid's sake. (80 shapes became 32 with a puddle and a pour in one room of a level.) What is near is the same to the point:
  compared with asking each particle in 240 million places, none was missing.
  Because meshes come into that list and go out of it as liquid runs, a particle that lies on a skin finds it again by the skin's own number and not by
  its place in the list.
- **The landing rule** (`Meets`): liquid that meets liquid goes on with what it met. Without it a jet arrives as
  lumps.
- **What it pushes a solid with** (`PushOf`, since 2026-12-24; experimental): what the liquid has lost there. In a step a
  particle loses `Lost_i = (its speed at the beginning + g Dt) - its speed at the end`, and `LostTurns_i` of how it goes
  round the beginning of the solver's space. Within the liquid one takes what the other gives, so what all of it has lost,
  the solids have taken: added up over all particles that is right by itself, whatever the pressure and the viscosity did
  between them. What is left to say is *whose* it is. Each particle's goes to the part of a body that is nearest to it
  **through the liquid** (`LeansOn`, `LeansFar`): a particle right at a solid leans on that, every other on what that
  neighbour leans on through which the way there is shortest. They ask one another four times a step (`LeanRounds`) and go on
  from the step before, so an orb knows all through within a few steps that it has struck something. Nothing is told through
  more than 60 spacings of liquid. Mass counts as `Density * Hits`. `Brings` is the same push, each bit of it times how fast
  the liquid came that gave it: no part is to go off faster than that.
  - What a part of a body cannot take of a blow (more than would bring it, and what goes along with it, to the liquid's speed) goes on along the blow into the part that it would run into in that frame, going as
    fast as the liquid came (`FSomaFluidPushes::GoesThrough`, since 2026-12-25): the solver puts all of it down to the part that is nearest, and an arm that hangs before the ribs is that. Not for a coat.
  - A coat's weight is left out (`CoatWeighs` 0): within 3 to 6 spacings of the solid, and up to two or three times what
    gravity gives in the step. What a pull does to a particle (`Pulls`, which has a creature of liquid keep its shape) is no
    part of `Lost`; that it holds the particle up is kept (`Upheld`), or the creature's whole weight would hang on whom it
    touches.
  - Which part each point of a solid is of is a number that the game gives (`FCloud::Part`, `FSurface::Part`, `FShape::Part`,
    from 1; 0 is nobody's). With none given (`Solids.MostPart` 0) nothing of this is worked out, on either side.
- **The pipe:** a spout puts particles in before they come out (`Age < 0`): they go straight at the sent speed,
  are not drawn or counted, and what is out lies next to them as next to liquid. So a stream has liquid behind it
  at the mouth and leaves whole. `Age == 0`: only just added.

### How long a step is

No liquid goes further in one step than `GoesAtMost = 4` particle widths, as long as `MostSteps` allow it. How many
steps a second it asks for is `HowOften() = max(StepsASecond / (1 + StepStretch), quickest / (4 * Spacing))`, and a frame
gets `ceil(Dt * HowOften())` of them (`StepsFor`), at most `MostSteps`. The quickest is taken only among particles with eight
neighbours or more, or just added (a lone flying drop does not set the step). `StepsASecond = clamp(sqrt(g / (0.5 * Spacing)),
30, 110)`: 44 at 1 cm, 57 at 6 mm, 63 at 5 mm, 70 at 4 mm.

Since 2026-12-27 (experimental) a few of them do not set it either: `MayBeQuick = 0.005` (`FSomaFluidSolver`, `USomaFluidComponent`;
`soma.FluidMayBeQuick` for every component at once). A frame gets the steps of slow liquid for as long as no more than 0.5 % of all
particles would go further than `GoesAtMost` in one of those. Particles with fewer neighbours are left out as before, and each
counts by how much faster it goes than what carries it (`Going - RideGoing * Rides`): what lies on a limb is taken along by the limb
and goes past nothing. As soon as more of them are that quick, the rule above holds to the last bit: a jet, a stream or a thrown lump
of more than 0.5 % of all gets every step that it got before. A smaller lump doesn't: one of 39 particles beside 16,000 is worked out
in one step and spreads to 8 cm instead of 15. 0 is the rule above at all times; the solver by itself has 0.

Three things belong to it, found in its first reading (2026-12-27, the solver's processor version outside Unreal) and mended right after:

- The rule above holds as soon as a single one of them would go further than `MostHops * Spacing` in such a step (8.6 m/s at 6 mm and
  60 frames a second, 11.5 at 8 mm). So far its way is looked at bit by bit; what is left of it a particle goes at once, and at
  13 m/s a quarter of a small lump went through a hand 2 cm thick.
- Within `Step`, what carries a particle goes as it does in this very frame (`Carried`), not as it did in the one before: a thin coat
  of water on a limb that stops short counted as slow in just that frame, and splashed to 44 cm instead of 31.
- How far "too far" is goes by how long such a step really is (`WillGo / StepsFor`). In a frame that takes more than `MostSteps` that
  is longer than an even share of it, and a whole lump could count as slow at 5.8 widths a step (densest 5.8 at the impact, not 4.5).

`HowOften(Dt)` asked before the step can say something else than within it, for only there it is known how fast everything goes that
carries liquid. The component puts its clock right by `LastWent`.

Why: a step costs the graphics chip much the same however little liquid there is (on an M2 Max 1.8 ms for 16,000 particles that lie on
somebody, 0.6 to 0.8 for 4,000), and at 6 mm and 60 frames a second a single drop over 1.5 m/s used to ask for a second one. With
16,000 particles of glue round somebody who falls about in it, old and new by turns within one run at some 55 frames a second: two
steps in 70 % of the frames before and in 13 % since, and 0.65 ms a frame less on the chip in the mean. What it might cost in
exactness was looked for with thrown lumps, jets, showers, splashes, drips and glue on somebody who walks, falls and lies in it, old
and new without a picture: the densest of any second 2.5 with both, nothing got out of the level, and a lump that is thrown strikes
as before. Tried first and left out: to leave the quickest 0.5 % out of the rule at all times. A lump then struck in slightly fewer
steps, and 68 to 71 % of it landed on somebody instead of 74 to 75 %.

`StepStretch = 0.2` (since 2026-12-24): a step may be a fifth longer than that while nothing in it goes further than the four
widths, which is slow liquid. Without it liquid of 5 mm took two steps a frame at 60 frames a second for the sake of a
twenty-fifth of one. Now one step does for a frame of up to 17.1 ms at 4 mm, 19.2 at 5, 21 at 6 and 27 at 1 cm. The edge lies
there on purpose: a frame just over it gets twice the work and stays late, so it must not lie where a game's frames do (a tenth
would put it at 17.6 ms for 5 mm). What falls, runs or is thrown takes as many steps as it did.

`MayLag = 0` (since 2026-12-28, experimental; `FSomaFluidSolver`, `USomaFluidComponent`; `soma.FluidMayLag` for every component at once): by
how large a share of a frame slow liquid may fall behind before it takes one step more in it. That edge lies where a game's frames do as
soon as the game can't keep up: at 6.3 mm a frame of 22 ms asks for a second step, is longer still by that, and the game stays slow
because it is slow. With 0.2 slow liquid takes one step until the frame is a quarter longer than the step may be (26.9 ms at 6.3 mm), and
goes on for less time than the frame took (`WillGo`), as any liquid does in frames that take more than `MostSteps`: 14 % slower at 40
frames a second, 20 % at 37. A stream, a jet or whatever else is quick takes the steps that it needs. It is not for a game whose frames
are always that long. Timed on a Mac (M2 Max) with glue on somebody, switched to and fro in one play: with 16,000 particles at 51 frames
a second 0.30 ± 0.08 ms a frame less in the mean, and 12 frames in 100 longer than 21.5 ms instead of 17 (a step spared is 1.8 ms of the
graphics chip there); with 9,000 particles 0.15 ± 0.04 ms. Glue and water at 25 to 42 frames a second came out alike with 0 and with 0.2:
41 cases of being poured over, falling into it, running through it and washing it off, on the processor.
It counts wherever a frame would take one step more, so between two and three as well. Particles under about 3.8 mm take two steps at 60
frames a second already, and are slower all the time with it (3 mm: by 11 %).

**Deep water in long steps** (mended on 2026-12-28, experimental). Until then thin liquid that stood deep did not come to rest if the steps were
long. Example: water with particles of 6 mm in a tank 20 cm wide, at 60 frames a second with one step in each frame, was at rest within 5 s if it was 8 cm
deep, and never if it was 10 cm deep. Half of its particles went faster than 1.8 cm/s, single ones at 1.0 to 1.5 m/s, and it cost its full time in every
frame. The limit was a number: `X = g * depth * step² / Spacing²`, the distance (in widths of a particle) by which the pressure at the bottom would move a
particle in one step if one side of that particle were open. Up to X = 5.5 the tanks came to rest, from 5.9 on they did not. Three faults caused it
together, and `PressSets` and `Spreads` now prevent each of them:

- *A gap between particles deep in the liquid counted as air* (`PressOpen`). The pressure of air is zero, so the pressure of the liquid round
  the gap shot a particle through it. Now an open direction counts as air only near the liquid's surface (`FindAirWays`; "Pressure" above).
- *A particle that the corrections had put back still had the speed of the movement before them.* The corrections at the end of a step (crowded particles,
  solids, `Spreads`) change a particle's position, but its speed comes from `Moved`, which did not include them. So the particle made the same movement
  again in the next step. Now the particle loses the part of its speed that the corrections have undone (`Undone`), at most down to the mean speed of its
  neighbours. This also damps liquid that swings from side to side, so it applies only where the liquid is deep for the length of the step:
  `SmoothStep(2, 4, Driven)`, where `Driven` is X calculated from the particle's own pressure.
- *A few quick particles passed their neighbours without a force between them.* `MayBeQuick` lets 0.5 % of all particles go further in a step than
  `GoesAtMost`, and in a step that long a particle can pass others that never come within its reach. Now a particle inside the liquid moves, relative
  to the mean of its neighbours, by at most `Reach()` (1.67 widths) in one step.

The last two do not apply at the liquid's surface (`PressOpen` = 1): with them thin puddles did not come to rest, and drops have to be free to leave the surface.
Measured outside Unreal with the processor's version, in a tank 16 cm wide into which a stream fell for the first second (0.8 litres a second at 3 m/s), with
one step a frame (`MayLag` as large as that takes, `MayBeQuick` 0.005). The speeds are the mean speed (rms) of all particles 6 to 8 s after the start, in four runs each:

| water | X | before | now |
| --- | --- | --- | --- |
| 5 cm deep, particles of 6.3 mm, 60 frames a second | 3.4 | 1.2 cm/s | 1.1 cm/s |
| 10 cm, 6.3 mm, 60 | 6.9 | 11.6 to 12.8 | 1.3 to 1.4 |
| 20 cm, 8 mm, 60 | 8.5 | 28 to 29 | 1.0 to 1.1 |
| 14 cm, 6.3 mm, 46.6 | 15.9 | 19.8 to 20.2 | 1.1 to 1.2 |
| 20 cm, 8 mm, 40 | 19.2 | 50 to 63 | 1.0 to 1.1 |
| 30 cm, 8 mm, 40 | 28.7 | 49 to 57 | 1.5, 1.8, 4.5 and 54 |

On the graphics chip of a Mac (M2 Max), after a stream had stirred the water for a second: 9 cm deep in particles of 6 mm, the fastest particle moved at 7.1 cm/s after 6 s and all of
them were at rest from 9 s on (before: 28.7 cm/s, and at rest from 11 s on). 6 cm deep in particles of 4 mm, 8.7 cm/s after 6 s and at rest from 11 s on (before: 74 to 153 cm/s until the
run ended after 14 s). The time of a frame differed by -0.09 to +0.12 ms, each value within 0.09 ms, so the change costs no measurable time there.

A tank that is filled and left alone can come to rest, and the same tank not come to rest once a stream has stirred it, with the processor's version and with the
graphics chip's. So test a change of the step with tanks that a stream has stirred, at 40, 60 and 240 steps a second, several runs each
(`SomaFluidTextbook` has one such tank). All tanks up to X = 25 came to rest in every run (25 cm of water, 8 mm, 40 frames a second: 1.5 to 1.6 cm/s).
At X = 28.7 one run of four did not. For loose water deeper than that use shorter steps (`soma.FluidStepRate 120`), or a pool that is a surface (`USomaLiquidComponent`).

Threads of honey, beads, balls that strike a wall, jets, a dam that breaks, coats on limbs that stop, hanging drops and liquid in the air gave the same
measurements as before. The same goes for waves 24, 12 and 6 cm long in water 2.9 cm deep (5 mm, 60 steps a second). Water that swings from one side of a tank to the other is damped a little
more: the logarithm of its height falls by 0.10 a second instead of 0.07 in a tank 20 cm long (4 cm deep, 6.3 mm), and by 0.06 instead of 0.03 in one 12 cm long (2.9 cm deep, 5 mm).

Tried by the processor's version, outside Unreal, one step a frame against two of half the length. Water has to have "Nothing
late" (below) for it, or it rocks by itself (mean speed, cm/s, after 14 s of standing or 10 after it was poured):

| water | two of 8.3 ms | one of 16.7 | one of 18.2 (4 mm), 19.2 (5 mm) | one of 16.7 without "Nothing late" |
| --- | --- | --- | --- | --- |
| 5 mm, stood 4 cm deep | 0.74 | 0.84 | 0.81 | 4.0 |
| 5 mm, poured, 2 cm deep | 0.87 | 0.99 | 1.05 | 5.5 |
| 4 mm, stood 3.5 cm deep | 0.72 | 0.82 | 0.84 | 6.7 |

Honey at rest, down a wall, on a ball, poured and thrown, and oil poured, by 4 and by 5 mm: the same but for what two runs differ
by anyhow. It is worked out in a tenth to two fifths less time (a step takes a few more rounds).

It is for slow liquid only. With the steps of quick liquid a fifth longer as well, in frames longer than `MostSteps` of them cover,
a lump of 11 litres (particles of 1 cm) that came down at 3.6 m/s at 15 frames a second was crushed to seven times its density,
and a quarter of it flew off at metres a second.

`TopSpeed = 1500` cm/s (600 until orbs could be thrown). A frame too long for its steps goes on for less time (`WillGo`),
so the liquid runs slow and does not soften. In play 8, 4 and 2 steps look nearly the same; the
component comes with 4, and a game that has little time left does with 3.

### Tolerances (numerics, not behaviour)

- Pressure: `PressEnough = 0.03`, as `max(PressEnough * 0.25 * 11 * g * Dt, 1e-5)`. Viscosity: `HoldEnough = 0.06`, as
  `max((HoldEnough * g * Dt)^2, 1e-8)`. Both solves end by the **worst single particle**, not the average.
- **Resting patches** (the biggest single gain in speed): particles go by patches of 128 that lie next to each
  other. In a solve, a patch in which nowhere more than a quarter of the allowed error is left (`LetsRest = 0.25`)
  rests for the remaining rounds; what was left before a round says who rests after it, from round 2 on
  (`RestsFrom = 2`).
- Conjugate gradients in the Chronopoulos-Gear form (two passes a round on the chip), the same form on the
  processor so that the two agree round for round.

## On the graphics chip

The game finds what is solid to the liquid, packs it and sends it with the frame's steps; the chip takes the
steps, shapes and skins the liquid and draws that frame from it; what the steps leave is read back and taken up
at the next frame. `soma.FluidGpuWaits 1` waits within the frame instead.

What makes it fast, in the order it mattered:

- Resting patches (above), and the pressure and viscosity begun from the last step's answer (the pressure a little ahead of it).
- Neighbours in two stages (`NearCS`, then `NearMostCS` / `NearBothCS`), bucket entries ranked by particle number,
  particles handed over in Morton order. Lists laid out 32 particles side by side
  (`NearAt: ((i >> 5) * MOST_NEAR + n) * 32 + (i & 31)`, `MOST_NEAR` 40).
- What holds for two particles over a whole step is worked out once and lies beside the list in sixteen-bit numbers, so
  that a round reads next to nothing else: which neighbour (18 bits) and how much its pressure counts (14 bits) in one
  word (`PressWith`); for the viscosity the line between the two, as long as the root of how hard they are to shear, and
  how much the neighbour's speed counts whichever way it goes, in two words (`HoldWith`). One form for any number of
  particles. The processor rounds the same numbers alike (`SomaFluidShort`), or the two would part by up to 0.016 cm a step.
  The chip rounds them by hand as well (`ShortOf`), not with `f32tof16` alone: each chip may round that in its own way, and a
  compiler may take `f16tof32(f32tof16(x))` for `x`. (Mesa's does. The viscosity was then set up with the whole numbers and
  solved with the short ones, and the two parted ten to a hundred times further than rounding explains.)
- **A group of threads for each crammed particle** (`NearMostCS`). Where a jet strikes, some 40 particles of 23,000 have
  more than `MOST_NEAR` round them. One thread to each, keeping a sorted list of the nearest, had the whole chip wait
  1.35 ms a step for those 40; 64 threads to each, going through what lies round it side by side, took 0.02 ms. (They
  counted how many are nearer than the one each looks at. Since 2026-12-24 they count how many pairs each lot has, one of them says how many
  whole lots there is room for, and they go through what lies there once more to write those down. There is no limit any more to how many
  are looked at.) `NearCS` counts them into the group count and writes which they are into
  `BucketSlot`, which the buckets are done with by then (`Lists`, `Listed`).
- **And for each that may meet others on its way** (`WalkMeetsCS`, 32 threads). `WalkCS` goes the way of all that meet
  nothing, and of the others only writes down which they are. In a jet at 570 cm/s some hundreds go ten bits of a way
  each and look round them at every one, and the other 26,000 waited for those: 0.66 ms a step, now 0.16.
  - **Fewer of them** (2026-12-24, later). What may be met is told from a table of what moves how, by blocks of cells (`WaysRound`). Blocks shared places
    in it, and were four cells wide. A drop that falls past a dozen of them came by somebody else's numbers at one or other nearly always, and of a stream
    that falls from a basin 2,080 in 3,622 were written down. Now the blocks are two cells wide and each has a place of its own: 740 of them, and 68 is
    what an exact look ahead finds. (Twice as many places as particles at the least. With half as many, the search for a free one is what takes the time.)
  - **And once for a way** (`MeetsOn`): the group asks for all of a straight way together, each thread one of the 27 cells round the end of each bit of it,
    another at each, without what was round the end of the bit before. Bit by bit, with all of them waiting for each other five times at each, the chip stood
    still for a hundred reads one after the other. What is met, and when, comes out the same: the moment is worked out from where that bit of the way
    begins in which it falls, as the processor does. (From the beginning of the way it is as near the truth. But of two that one comes to at the same time,
    as in a ball of honey that strikes a wall, the other was taken now and then, and one drop in five thousand lay a millimetre from where the processor
    had it.)
  - Both together, a step of the walk before and now: that stream 1.80 and 0.71 ms, a crowd of 49,000 at a landing 2.30 and 0.64, water off a ball 1.04
    and 0.37, a pool of 31,000 with something going through it 1.39 and 1.09, a jet of honey 0.44 and 0.22. (The chip was not at its full speed. In no scene does a
    whole step take longer.)
- **Reading four at once**: a pass takes as long as its longest chain of reads that each wait for the one before.
  Eight at once is slower. The solves' rounds (`PressCS`, `HoldCS`) also ask which the next four are, and what holds
  them, together with the last four's numbers: with the short numbers above, that took the pressure from 0.48 to 0.31 ms
  a step at 26,000 particles and the viscosity from 1.13 to 0.62.
- What a round adds up over a patch is added eight by eight, which has the group wait for itself twice and not eight times.
- Rounds asked for by what the last step took (`Took < Had ? Took + Took/8 + 2 : Took + Took/2 + 8`), by indirect
  arguments, so that no round waits on a read-back.
- Solids: a skin's points in round cells, as many of them as it has points for (`FCloud::CellsFor`: 8 to 64 a side); a bit a
  cell for "a skin is near"; what moves how by blocks of 2 by 2 by 2 cells; places between a skin's vertices once per edge; what is
  solid found and packed on the game's threads while the chip works. (It was 64 a side whatever lay in them: a megabyte to
  clear, to fill and to send in every frame, for a ring of 700 points as for a body of 50,000.)
- **Few of a fine mesh's points speak for it** (`SomaFluidSpeakers`, `FCloud::Speaks`, since 2026-12-25). A drop finds a surface by all points within two
  spacings of it, so what it costs goes by how fine the mesh is, and for a coarse liquid that is far finer than it can tell: a drop of 2 cm looked at 180 to
  210 points of a character that has 9,460 vertices, and another may have four times as many. Now those that speak are chosen once, on the
  mesh as it was made: in their order each that nobody speaks for yet does, and speaks for all within 0.35 of the reach that face within 60 degrees of it (so
  the two sides of a thin thing each keep their own). Only those are sorted for `Nearest` and `Another` and sent to the chip. `EachNear`, by which the marks,
  the pushes' parts and the eyes go, has all of them. How far that is from the truth, against the nearest triangle of the posed skin, for 11,900 places of
  drops at 2 cm: with all points half are off by 0.11 of a spacing, nine in ten by 0.42, 99 in 100 by 0.83; with a share of 0.2, 0.27 and 0.35 by 0.11 to
  0.12, 0.37 to 0.38 and 0.95 to 1.09; with 0.5 by 0.13, 0.45 and 1.38. Which way the surface faces is told as well as before up to 0.35, too. The worst are in
  folds (hands, armpits, between the legs), with all points as with few. At 0.35 a drop looks at 62 to 71 points where it was 180 to 208.
- **What nothing speaks through isn't there at all** (`FSomaFluidLearnt::Reads`, `soma.FluidBetween`, since 2026-12-26). The places between a mesh's vertices that speak for nothing were posed and sorted in each frame for the marks alone, and
  those go by the vertices, all of which stay. In a wide garment with 12,800 vertices and drops of 8 mm that is 47,000 of 85,000 places.
- **Cloth that hangs away from its bones is looked for where it hangs** (`FSomaFluidSkin::Hangs`, `soma.FluidHangs`, since 2026-12-26). Which stretches of a mesh are near a drop is told by its bones, widened by how far it strays from them. A wide garment that
  is worked out as cloth strays 40 cm, so all of it counted as near for a few drops. Of one that strays more than 8 cm, each stretch is noted as it hung a frame or some ago, and looked for there, with room for how fast that changes.
- What the two bring together: beside pools, with a body in such a garment and at times a second, close cloth mesh over that, finding what is solid took 3.5 ms a frame on average where it was 4.3, and 6.2 where it was 7.3 in the four heaviest seconds (M2 Max,
  2026-12-27). Drops lay no deeper beneath the skin and the two cloth meshes: six pours of stretchy liquid and four falls with each. Each has its setting to go back by (0).
- **Fewer that speak on what is drawn is no way to save** (tried at 0.45 of the reach where it is 0.35, on cloth too): on that machine it brought nothing, and stretchy liquid lay behind the outer face of the close cloth mesh more often in each of six pours, by a third in all.
- **The programs are made ready before the first drop is there** (`FSomaFluidGpu::MakesReady`, since 2026-12-25). On Metal the engine makes a compute program at its first dispatch, on the thread that hands over to the chip:
  not as its state is set, and not when it is asked for ahead, which there gives an empty shell (`FMetalComputeShader::GetPipeline`; and the editor's program asks for nothing ahead). So each is dispatched once by a count of groups that is
  none. A cold start on order, for whoever measures it again: one more line at the head of each program that the system can't know, `if (i == 3735879691u) return;`, with another number each time. The first water then took a frame of
  720 ms, and 17.5 with all made ready before, in 783 ms.
- **A skin is read before the first drop is there** (`FSomaFluidSkin::LearnsAhead`, since 2026-12-25). What the two above need of a skin is worked out once: its triangles, which of its vertices
  are one, where a place between them is wanted, and who speaks. That held up the frame in which the first drop came to it by 11 ms. Now `NoteSkins` has it read in a task as soon as there is liquid
  within 150 cm of a skin that isn't known yet, and the first drop finds it done (3.6 ms, what is left is to fit it as at any other time). What breaks over somebody or bursts at them comes
  from no distance at all, though (a creature's blow: 5.5 and 7.8 ms, in two frames). So since 2026-12-26 each loose liquid has everybody's skin read early as well, at its second look at who is
  there, one that holds nothing yet too (`FindThings`), and goes by that where the liquid is quicker than the task. (That holds from its first tick, whether or not anybody has asked it for
  anything: at first those of a splash and of what flies off a creature slept until their first drop, and learnt a skin in that very frame, 5.5 and 5.9 ms.) With another grain it is read there and then as before. Where a place between vertices is wanted goes by how the bones hold the body as it is read, for skin that is drawn out
  wants more of them: by the mesh as it was made a tenth less honey stayed on somebody in one of three pours from over their head (five times each: 793 drops of 0.8 cm after 12 s, where it was 877).
- **Skins and clothes only where a drop may come to them** (`NoteSkins` and `GatherSkins` in the component,
  `SomaFluidSkins.cpp`). Fitting what a body wears is what costs, and what is near the liquid has to be gone through on the game's
  thread. So this goes by the bones first, which say about where each run of up to 128 vertices is (`FSomaSkinRuns`).
  Round every drop, and round the way it may go until the solids are found again (`FSomaFluidGoes`), a room is marked out,
  for each character by itself (`FSomaFluidRoom`). A piece is asked for only if one of its runs comes into that, and only
  those runs are gone through. How far a vertex may lie out of its run's box (flesh that swings, cloth held off the skin) is
  taken from how far any has been seen to, and half as far again. Two things came out only with a ball that flies through a
  stream into a body. Nothing that a drop does says that it is about to be struck:
  so whatever goes fast is noted, whoever's limb it is, a thing or a sheet (`Notes`), and a drop near that gets as much more
  room as it may be knocked (`Strikes`; put into the same room besides, as long as its blocks are fine enough for that: `FillsMore`).
  Where liquid lies nearly all over somebody next to nothing could be left out, and to find that out goes through every drop on
  them, on the game's thread and twice: 1.8 ms a frame with 8,200 drops of 0.8 cm on one character. So where seven in eight of a body's
  runs are near, or more, all of its skin is looked at for twelve ticks without asking, or until a quarter of the drops
  have gone (0.2 ms; since 2026-12-26). And a piece that no drop is near keeps its place in the list of solids, with nothing
  in it: a drop knows what it touches by its number there, from one tick to the next, and with a piece out of the list all
  that come after it have another. (Until 2026-12-25 all that a character had on was fitted, brought over and sorted wherever
  the liquid was near it at all, for a few drops on its head and one by its feet as for litres.)
- **And so what is drawn** (a cloth that a game shapes itself: `LiesOnTag`; `FSomaFluidDrawnReader` in `SomaFluidSkins.cpp`, the first half of `Gather`). It has a room round the drops too, one for all
  sections of its mesh, and gives only what is in that, in lots of 1,024 places on many threads that are put one after the other in their order. How fast it comes at a drop is told by the places near
  the liquid and by one corner in sixteen of all the rest: something thrown at a drop is to be looked at before it is there. What lies between corners that are far apart, and which of all these speak
  for it, goes by its shape (some 10 ms for a cloth of 30,000 corners), and that changes: one that is unrolled lies in folds until their turn comes, and then sinks onto what is
  under it. So it is read beside the game's thread: first when liquid is within 150 cm of it, then as often as its triangles' sides have grown by half (more than one in fifty of them) or shrunk by a
  third (more than one in five), at most every ten ticks, and taken up exactly three ticks later (waited for, should it not be done by then), so that it comes out the same on every machine. From when it is seen to have drawn apart until
  then all its corners speak. `fluidd t=` says how often it was read, and how many points speak. What this leaves out it leaves out rightly: `soma.FluidRoom 2` counts for what is drawn as well.
  And what lies under something else is no solid at all (`soma.FluidUnder`, since 2026-12-25): whoever draws the mesh knows which of its corners lie under another of its sections, and which vertices of a skin it lies over
  (`GetUnder`, `SkinUnder`; a place between three corners is left out where all three are under). Of a cloth that is drawn by two surfaces, one over the other, both and the skin itself were solid until then. `fluidu t=` says how many are left out.
  (The room was tried on several threads too, each with rows of blocks to itself: switched back and forth in a play that cost 0.4 to 0.5 ms a frame more than on one. The helpers are at the poses then,
  and the game's thread waits for the last share.)
- **Nobody waits for them** (`FSomaFluidSkin::TakesLast`). A skin or a garment is there some milliseconds after the pose is, and the game's
  thread stood still that long in the middle of its frame. Now the liquid goes by the last frame of it, with each vertex taken along to where its
  bones have it in this one: what had been done to it then, besides what they do, is added to where they have it now, turned as they have turned since, by
  their shares (`Taken`). So a limb is where it is, however fast it goes, and what is off is only what has been done to the vertex besides within that
  one frame: flesh that has swung on, a garment that has been fitted anew. That is made good a frame later: how fast a place goes
  is told from where the liquid was given it then to where it is given it now, so that a drop goes with the surface it lies on, and not a little
  past it in every frame. It is always the last frame, also where this one's is ready by then: or the same scene would run otherwise from one time to the
  next, by how busy the machine is. This frame's is begun at once meanwhile, on other threads, and the renderer has it that much sooner. It is waited for
  still where a body has just been put somewhere else (`Restart`), where there is no last frame, by a skin source that does not tell
  (`GetLastMoved`), and where a film is drawn as a mesh of its own over the skin, which has to lie on it to a hair (`ShowWet`; not where the wetness map shows it).
  Whoever wants all of a skin, wherever the liquid is, goes by the last frame's in the same way (since 2026-12-28): a wash (`WashOver`), a ball of liquid that bursts on somebody, a film
  that something takes up. Until then each of these had the skin and all that is worn over it worked out at once, and the game's thread stood still for it: 4 ms a frame on average, and up
  to 10, for as long as honey ran down somebody in loose clothes.
  `bWaitsForSkin` on the component, or `soma.FluidSkinWaits 1`, waits as before.
  How far off the surface that is, honey on a character, sixty frames a second, two plays of each, on average and at the one worst place: 0.003 and 2.4 to 7.4 cm in a
  sprint (twelve pieces on a hard body), 0.013 and 4.4 to 6.6 in a sprint in loose clothes over a soft body, 0.002 and 1.3 as a ball knocks it down, 0.002 and
  1.2 under a jet. More than a millimetre off are at most 9, 32, 6 and 2 places in a thousand, more than five at most 1, 2, 0.2 and 0.02. (In three of the four
  sprints the worst was a place of a piece of clothing, which the fitting itself moves by that much within the one frame: who waits for it has the same jump, a frame sooner.)
  What the game's thread has for it, on a cloud machine with four cores and nothing drawn, with room between the frames: 190 drops on twelve pieces of clothing held it up
  for 33 ms a frame and do for 14, on two pieces for 15 and 7, with none for 9 and 7.
- **Each of their vertices once** (`Wants` and `Lays`). What is looked at are places, on a skin of wide triangles mostly such as lie between its vertices: for drops of 0.6 cm a
  character's body has 9,460 vertices and 43,700 places between them, and each place is asked for up to five times a tick (where it is, was and was before that, how fast it goes,
  which way it faces). So the vertices that the picked runs go by are laid out in the liquid's space first, once for each pose, and kept for the two ticks in which it is asked where they were.
  It makes no difference where a vertex is only read off its frame. Where it is taken along it is most of the work: each place by itself, finding what is solid
  took 17 of the 30 ms that were left with twelve pieces on, and since takes 4.5, as with waiting.
- The skin: culled by blocks. A block's own 8 by 8 by 8 points are worked out by eight groups, 4 by 4 by 4 points each, 32
  threads a group each reading one part into shared memory and working two points; the points a block shares with
  the next ones are copied from them. Nearly all of the time is the sum over a group's list of parts at every one of its
  points, whether a part reaches it or not (a quarter of them do): what makes it quicker is shorter lists. (With 9 by 3 by 3
  points a group, the shared points worked out twice and more, and the whole block's list wherever more than 256
  were in a group's, 26,000 particles of honey under a jet took 1.37 ms and not 0.54, 31,000 in a pool 0.99 and not 0.39, by the
  shaders themselves outside Unreal. Drawn in a game since, round a slime; its time has not been taken there.) A block lists only the parts that reach a point of its own; in
  a skin over every liquid also those that reach the shared points alone, for the looks: `SkinLooksCS` asks the block's list for all
  that reaches a corner, and without them up to one corner in thirty had the wrong liquid's look, along the blocks' last cells.
- The looks of a skin over several liquids (`SkinLooksCS`; with one liquid they are not worked out at all): a block that only
  one of them is in (told in the upper eight bits of `TableDone` as its list is filled) has all its corners look as that one
  does; in the others sixteen parts at a time are asked whether they reach the corner. For two liquids that lie apart it takes
  0.55 of the time (0.3 where they are spread thin), for two mixed through and through 0.7 to 0.9, and gives the same. (Telling
  a group of threads the parts together, as the field does, took twice as long: a corner needs few of them, and each thread
  would wait for all.)
- The film map's painting (`WetPaintCS`): a tile's 64 threads look once, together, for what lies in reach of the tile, and each
  goes through that for its own texel (each used to look through 27 cells for itself); and a texel that is as wet as can be with
  the one liquid that lies there is left alone, as most are where a coat lies. How far a tile reaches is taken from where its
  texels are in this frame: by how far they lay at rest, skin drawn out to twice its length got dry lines between the tiles. By the
  shader itself outside Unreal, a body half covered by 9,000 particles: 0.12 ms and not 0.25, and the map the same to the last
  number. Its time has not been taken in the game.
- What is drawn (`SomaFluidShape.usf`): a particle's neighbours gone through once for where the middle of them is and how they
  are spread, and how much of each lies on a solid kept with the layer's depth: 0.44 ms and not 0.50 for 26,000 particles under a
  jet (outside Unreal as well); the corners of the skin come out within 0.0003 cm of where they were.
- What springs back costs nothing where nothing does (`bStrands` 0: its pass is not asked for and its arrays are one number long).
  Otherwise it is one pass a step over the neighbours (`StrandsCS`) and more to read where the viscosity's equations are set up
  (`HoldSetCS`): the rounds go by the same short numbers as ever. **Not measured on a chip.** On the processor there are as many
  rounds as without it where cheese lies, pours and splashes, and a frame takes 6 to 21 % longer. While a string is drawn it is some 30
  rounds of the viscosity's and not 13, and a frame takes a third longer out of a pool and twice as long between two boards.
- What the solids are pushed with costs nothing where nobody is to be told (`NumPushed` 0: its passes are not asked for and its
  arrays are one number long). Otherwise five passes a step, `LeansCS` four times and `PushesCS`: my reckoning is half a
  millisecond a frame at 50,000 particles, **not measured** (`soma.FluidGpuParts 1`, "pushes"). Two rounds would be half of
  that, and lose 1 to 6% of a blow. The sums are whole numbers of 64 bits in two words each (`AddsTo`), counted in powers of
  two as finely as the fastest and heaviest particle allows (`PushPer`): the same in whatever order the threads come.
- The frame's order: nothing in the game waits for the chip unless asked to.
- **Several liquids at a time go side by side** (2026-12-25; `FSomaFluidTape`, `SomaFluidSetsOut`, `soma.FluidGpuBeside`). A pass takes the chip as long as its longest single thread, and hardly longer for the threads of another
  beside it: 40 reads one after another took an M2 Max 8.5 to 10 microseconds for 64 threads as for 8,000, and 11.6 for 16,000. So two small liquids one after the other take twice what they need. What all of them send in a frame is
  kept until the world's actors have ticked (`FSomaFluidGpu::Goes`; `Take` sends it off if it comes first), and up to `SomaFluidMostBeside` (4) go in one graph. Each writes its passes and their barriers down first; then the first
  ones of all go together, then the second ones. They meet again where a part of a step begins (`Meets`), so that whoever needs fewer rounds waits for nobody and holds nobody up. Each keeps its own arrays, sums, rounds and
  argument buffers, and comes out as it does alone, to the last bit: 1,469 runs in twos, threes and fours in a play with a creature made of liquid, each worked out once more by itself and every byte that came back compared.
  Two of some 3,700 particles, one with two steps a frame and one with one: 3.7 ms a frame, where it was 4.6 (by turns of 24 frames in one play, two other games drawn beside it). One that is timed part by part (`soma.FluidGpuParts`) goes alone.

- **And so does what is solid to them** (2026-12-26; `GathersTogether`, `soma.FluidTogether`). Finding that is the greater part of what a liquid costs the game's thread, and several near one body go through the same skin, one after the other. The first
  component to tick in a frame begins the tick of every other that has steps on the chip and that nothing keeps from ticking (`MayTickNow`: the same tick group, and all that it waits for has ticked), and a gathering is in four parts for that: what has to
  be asked on the game's thread (`GatherBegins`), the skins, garments and sheets (`GatherBodies`: side by side, one thread to a liquid), what stands in the level (`GatherStands`, which asks the world, one after the other), and the sorting and packing for
  the chip (`GatherEnds`: side by side). Then the steps are taken up, for all of them at once, since they are one piece of work to the chip, and what they left marked is found side by side as well. The others go on from there when their own tick comes
  (`bGathered`): what has been poured into one meanwhile waits for its next tick, for what is solid round that isn't known, and where some of it has been taken out meanwhile the marks are found anew. Four liquids round a character with a cloth over it: 3.3 ms in turn, 1.7 side by side. Held
  against finding it in turn, in the same frame, 5,234 times: the same to the last bit, but for five frames in which a skin was learnt between the two.
- **And the game's thread waits for less of it** (2026-12-31; `soma.FluidBeside`). Several liquids at once round three skinned meshes with loose cloth held it up at three places. The skins of this frame that nobody waits for here (the liquid goes by
  the last frame's, `bWaitsForSkin`, and these are for the picture) were begun first of all, and took the cores from the gathering that the game's thread was waiting for. They are noted now (`SkinsToBegin`) and begun when all have gathered
  (`BeginsSkins`). What stands in the level was asked for one after the other: each asks for itself now, as soon as it has its bodies (`GatherStands`), while the longest is still at it. And the sorting and packing for the chip is a task of its
  own (`SortsBeside`) that goes on beside the rest of the tick, where it had been waited for: what is solid is wanted again only when the next steps are sent. Whoever wants it before that asks for it by `FSomaFluidState::SolidsReady`.
  Six liquids with 3,000 to 15,000 particles, by turns of ten frames in three plays, where a frame took 17.6 ms or more (20.5 on the average; M2 Max): 1.1 ms a frame less (give or take 0.3). Held against the way before in the same frame
  12,498 times: the same to the last bit, but for 22 more in which a skin was learnt between the two.
- **Each takes over its own** (2026-12-31; `soma.FluidTakesBeside`). What the chip had left was taken over on the game's thread, one liquid after the other, once all had gathered: 0.8 to 1.5 ms a frame with six of them. One whose last steps are
  done by the time it has gathered (`FSomaFluidGpu::IsDone`: any thread may ask that, once the game's has heard by `IsSent` that they were sent off) takes over what they left in its own job and finds its marks there, while others are gathering still.
  The rest are waited for together (`Waits`), and do it side by side. In the frames above, where they took 20.7 ms on the average, the three (`soma.FluidBeside`, `soma.FluidFilmBeside` and this) take 2.0 ms a frame off (give or take 0.3), 2.1 of
  the game's thread; without this one it is 1.6 (0.4), and 0.4 (0.5) of the game's thread. Taken over once more on the game's thread by a copy of the solver, 8,355 times: every array and every mark the same to the last bit.

- **What goes to the chip and comes back is copied on all cores** (2026-12-27; `SomaFluidCopies`). One core more was called for every 4,096 particles, so that 16,000 had five at work. Now it is one for every 1,024, and for every
  2,048 of the points of what is solid; fewer than 2,048 of either one core copies by itself, as before. The points are sorted twice, the ones that speak and every one: both at once now (`SortCloud`), unless there are fewer than 4,096. And
  what flows back into a pool is looked for only in the pools that a run of particles may be in (`TakeBack`, `USomaLiquidComponent::MayHold`), no longer in every pool of the level. With 16,000 particles on a character and
  fourteen pools in the level that took 0.7 ms a frame off the game's thread, of 15.3 (M2 Max, by turns of 24 frames in one play). It is the same liquid to the last digit. What adds up places or speeds in runs keeps the length of its runs ("SomaFluidHeld": 256): cut otherwise, a sum is rounded otherwise.
- **What lies on a skin is found with less looking** (2026-12-27). Which points of a skin are near a particle is looked for in cells of 1.2 cm, some 70 of them for a reach of 1.9 cm, and most of those are empty. The cells of a row lie one after
  the other, so `EachNear` goes through what lies in a row in one run and no longer looks up each cell; and what is asked of a whole skin is asked once (`FSomaFluidMarks::Find`). The box round its points is worked out beside their sorting (`SortCloud`).
  With 18,000 particles on somebody in a loose garment that takes 0.6 ms a frame off the game's thread, of 16.7 (M2 Max, one recording of 305 frames in which old and new took turns). It is the same liquid to the last digit. Tried and left out, since it
  brought nothing: all that a particle takes to the chip copied in one loop in place of three, and all that comes back in one in place of four.

What a pass cost at 52,000 to 60,000 particles (ms), before the changes of 2026-12-24 (short numbers, groups for the few
that have more to do, the sums, the skin's field; what a step takes since is under "How to check a change", 2): viscosity 3.1 to 3.6,
pressure 1.4 to 1.5 and 1.2 to 1.3, walk 0.9 to 2.0, neighbours again 0.5 to 0.7, the skin's field 2.1 to 2.3, evened
normals 0.65, shape 0.57. At 20,000 particles a solve is bound by the number of dispatches (5 to 6 microseconds each
with its barrier), at 40,000 and more by memory traffic.

Engine facts that cost time to find (Unreal 5.8, Metal):

- **Never edit a shader file while a take is starting or running.** The take hangs at "ShaderTypesReady" and has
  to be killed.
- A shader compile error ends an unattended run as a crash. With `-dpcvars=r.AreShaderErrorsFatal=0` the run goes
  on, the log has the error, and the liquid falls back to the processor (`FSomaFluidGpu::CanRun` finds its shaders
  missing).
- A direct dispatch of 0 groups runs 1 on Metal; a zero-group indirect one is safe. Under 65,535 groups an axis.
- With shader model 5 Metal has places for 31 buffers a pass (`METAL_MAX_BUFFERS` in the engine's MetalRHI). With shader model 6
  (macOS 15 on an M2 or later) the engine's own settings have bindless on (`BaseMacEngine.ini`), and that is no limit any more.
  The most that a pass has is 31, `WalkMeetsCS`: it is full, and
  whatever it is to have more has to go behind something in a buffer that it has.
- A group of threads for one particle needs a barrier within a loop whose length the data decides. That compiles for
  shader model 6, Metal and Vulkan, which is all these shaders are made for; the older compiler of shader model 5 refuses it.
- An array that a thread keeps for itself and indexes by a variable (`uint List[40]; List[To] = ...`) lies in memory on
  Apple's chips: every step of a sort in it waits as long as a read of a buffer does. Shared memory of the group does not.
- `isnan()` compiles as never true: use `IsNumber`. `SomaFluidCommon.ush` includes only `Platform.ush` (no `PI`).
- An RDG pass's lambda may capture only so many bytes: big parameter structs go in the graph
  (`GraphBuilder.AllocObject`) and are captured by pointer. Each pass needs its own copy of the parameter struct.
- The engine's pool of buffers hands one on only to whoever wants one of just that size (in whole 64 kB), and keeps what nobody wants for 30 frames.
  Working buffers of just the size that the particles of the moment want, whose number is another in every frame, were there in up to 26 sizes at once:
  250 MB more for 15,000 particles, on a Mac another block of the chip's memory fetched in the middle of a frame. So their sizes go by steps (`SomaFluidRoomFor`).
- That pool hands a buffer on within a frame as well, and on Metal and Vulkan the first upload into a buffer runs before everything else that the frame has asked of the chip. A list that is uploaded into a buffer
  that a shader wrote earlier in the same frame is therefore overwritten by what that shader wrote. It happened to the list of what wets a skin: with more than 8,192 particles on it, it was as large as the list of tiles that
  the skin painted before it had just written, and got that buffer. The pass counted on through the wrong numbers for half a second, and once until the system ended the game. So what is uploaded, what shaders write, and
  what is uploaded and then written over are of three kinds, which the pool can't mix (`SomaLiquidBuffers.h`). A new list has to be made as one of them, and not by
  the engine's `CreateStructuredDesc` or `CreateStructuredBuffer`.
  The second of two thick coats that began in one frame was invisible for the same reason. In the engine this order is in `FVulkanBuffer::Unlock` and `FMetalRHIBuffer::Unlock`.
- Of a new `UTextureRenderTargetVolume` the engine empties only the first slice, on every platform and by `UpdateResourceImmediate(true)` as well: it calls `ClearRenderTarget` without saying which slice, and that is slice 0 then.
  The others hold what lay in that memory before. The thick coat writes only the voxels near a mesh's skin, and vertices that lay among the rest stood out by what those held: a flat sheet, metres wide, that stayed for as long
  as the coat did, by chance, in two of nine takes on a Mac. So empty all of a new volume with a pass of one's own (`FSomaThickCoatGpu::Empties`).
- Render-query timestamps are useless here: `soma.FluidGpuTimes` keeps its own timeline. No async compute in 5.8.
- Translucent films are drawn after single-layer water; only one overlay per material slot; a render target the
  chip writes needs `bCanCreateUAV`; `FStaticMeshDataType::TextureCoordinates` holds at most 4 entries.
- The engine saves the current `sg.` quality levels into the project's `GameUserSettings.ini` whenever a game
  ends. A timing run that is not to change what the project starts with applies a level's settings without changing the level
  (`UE::ConfigUtilities::ApplyCVarSettingsFromIni("ShadowQuality@2", GScalabilityIni, ECVF_SetByScalability)`).
- On a Mac the engine gives a game 4 worker threads, however many cores there are, unless the game asks for more. Unreal's `ParallelFor` makes at most
  6 batches a worker: many short stretches, the named form, `EParallelForFlags::Unbalanced` for batches of one.

## What is drawn

- **The skin** (`FSomaFluidSurface`, and `SomaFluidSkin.usf`): surface nets on blocks of 8^3 cells, a cell as wide
  as the particles' spacing (`soma.FluidCell`), a rounded maximum of layers (`FSomaFluidLayer`: what lies on a
  solid) and blobs (`FSomaFluidBlob`), level 0.5.
- **A skin that nobody sees is not made anew** (`SomaFluidWhoSees`; `soma.FluidSkinUnseen 1` makes each in every frame). Liquid that is in no
  player's sight keeps the skin it has, but for one frame in sixteen, and so does what has been behind something for a quarter of a second, but for one
  in four. What else looks at it, a mirror or a lamp that throws its shadow, is known by its having been drawn in the last frames. Its steps
  go on as ever; only the look waits. The cameras are where they will be for the frame by then, so what comes into sight as a player turns has a
  new skin, and what comes out from behind something shows one that is three frames old at the most. (The skin of 22,000 particles takes the chip 3.4 ms a frame.)
  **Where nothing is ever drawn** (`FApp::CanEverRender()`: not on a dedicated server, nor in a test with `-nullrhi`) it has no skin at all, and what each
  particle would be drawn as is not worked out either (`SomaFluidShows`; `FSomaFluidSolver::Shape(false)`). How it lies on what is solid is found there as ever, for
  the steps go by that (`Rides`, `FilmThick`): it goes the same way to the last digit with its skin and without, which `SomaLiquidTry` holds the two against each
  other for. `soma.FluidSkinUnseen 1` has the skin made there all the same, for a test that looks at it (`FSomaLiquidStage::Sets` sets it).
- **How fast each corner goes** (`GoesHere` in `SomaFluidSkin.usf`; `SomaLiquidGoes.ush`; since 2026-12-26): as the nearest does of the first few particles that are found to reach its cell. The skin is another mesh in each frame, so only the liquid can know it, and without it whatever smooths the picture over
  several frames (TSR, TAA) left out most of the small drops that flew. It stands in the blue and the alpha of the corner's colour, ten bits a direction by the root of it, up to 20 m/s, right to 3 mm/s at 10 cm/s and to 2 cm/s at 3 m/s. The colour has sixteen bits a part for that (`Tint`, 8 bytes a corner), and two bits in it that no
  colour of eight bits a part can have, so a mesh of anybody's in one of these materials says nothing by its own colours. The vertex factory gets it only as something to read (`ColorComponentsSRV`): given as a stream too, it ends the game at any but a colour of eight bits (`FLocalVertexFactory::SetData`).
  The materials pass it on as a World Position Offset that only the previous frame has. The engine's water writes how it moves as it draws its depth, for each material that has such an offset (`ProcessVelocity`, SingleLayerWaterRendering.cpp); a metal is solid and has it written because its component says that it always moves (`bAlwaysHasVelocity`).
  What it costs, on Linux with a processor in place of a graphics chip (a splash that fills a third of the picture, 1280 by 800 at 70 %, TSR at its second level; on the average over 44 frames): on the corners nothing that can be told apart (2.1 ms and 2.6 without it, of 65 for the whole skin); the depth pass of the water 105 ms in place of 66, of some 1,210
  for a whole frame. `r.TSR.Resurrection 0` takes 81 off the smoothing. Not timed on a graphics chip yet.
- **How far about a skin can reach** (`BlockBase`): its blocks are counted from a corner, 2,048 of them along x and y and 1,023 along z, each of eight
  cells: 82 m and 41 m for particles of 5 mm. As long as all of the liquid lies closer together than that, the corner is its own low one. Else the
  blocks are those round whoever looks (`ChipSeen`: a quarter of them ahead of the first player's camera), 61 m ahead and 20 m behind, and
  what lies further off has no skin until they come nearer. The trace says so then: "some of it lies too far off to have one".
- **By thickness** (`Shape()`): what lies on a solid no deeper than about three particles is an evened layer of
  its true thickness; deeper liquid is drawn by the particles themselves. A layer of deep liquid has no volume
  (`LayerSpan`). This removed the seam where a thin coat ran off into a thick one.
- **Thin films:** a film's drawn thickness is `Whole * (Even + Lift * Thin)` (`FilmLeast` 0.05, `FilmWhole` 0.11,
  `FilmLift` 0.1, `FilmTrue` 0.35 cm); with no film the skin is put 0.1 cm inside the solid (`FILM_UNDER`), so that
  nothing is drawn. A lone particle of a liquid that wets is a flat disc. A film of particles at their rest
  distance is 0.3 particle widths thick (0.18 cm at 6 mm, 0.12 at 4 mm): **a coat thinner than that cannot lie
  closed**. That is a limit of the particles' size, and the painted film beneath has the same look, so the gaps do
  not show.
- **Evened normals** (`EvenFacing = 2`, two passes on the chip) take a faint weave out of the shine.
- **One skin over several liquids** (`bDrawnAsOne`, `M_SomaLiquidMixed`): eight looks a corner as shares in texture
  coordinates 1 to 4; a table of looks holds every number of `FSomaLiquidLook` (`USomaLiquidMaterials::PlaceOf`,
  `LooksOf`, `LooksRow`), so **a new number of a look needs the materials made again**.
- **Veins** (`FSomaLiquidLook::Veins`, `SomaFluidVeins.h`). Two smooth fields in four dimensions (place, and time in units of how long the stream takes for twice
  `VeinsApart`) are looked up once, as a particle is born; it keeps the two values, a byte each (`FSomaFluidSolver::Veins`; 0: none). They ride with it to the chip in `CarriedOn[k].w` and
  `BlobSkew[i].z`; the skin gives each corner their mean, by the square of how much each particle counts there, as its last pair of texture coordinates; and the material draws a line where the one or
  the other passes 0.34, -0.36 and 0.55 (their difference), as wide as `VeinsWide` is of `VeinsApart`. So a line is as thin as a point of the picture lets it be, whatever
  the particles' size. The mean is taken for the way from 0 only, and the distance is the particles' own on average (`SomaFluidVeins::Between`, `SkinLooksCS`). Particles that come from all over the stone,
  as they do wherever it has splashed, have a mean of half their own size and less (reckoned for a skin that reaches 1.6 to 2 spacings: 0.56 to 0.41). With that few of the veins' values were passed there: the
  stone was much the same all over on whoever it had struck, plain white with a lamp behind it. Where the mean is less than a third of their size, as where it turns round, it is three times as long and no more. On the processor the mean is taken at places two cells apart and
  evened between them, as the looks of several liquids are, on the chip at the corner itself: a vein lies up to some millimetres beside the other version's.
- **The colour rule:** light's way through a layer is thickness times `lerp(In, 1/In, layer?)`, with the bent-light
  cosine `In = sqrt(1 - (1 - C^2) / 1.45^2)`. The engine's single-layer water dims what is behind it by
  exp(-(absorption + scattering) * depth), and the loose liquid's material scales that to its own thickness.
- **The film on skin** (`M_SomaLiquidFilm`, `FilmOver`, `FilmMap`) is the engine's Thin Translucent shading. What
  is seen is (lit colour) * Opacity + what it throws back + skin * exp(-Stops / In) * (1 - Opacity), with
  `Stops = (Takes + Scatters) * CoatTints * wetness`. With `CoatTints` 0 it is the coat there was (water, pearl,
  oil, glue: compared before and after, the same); honey's 0.3 lets about (0.87, 0.68, 0.24) of the skin through.
  The loose liquid thins out to the same look at its edge (its light goes through `Said.x + CoatTints * Thin` cm
  there), so liquid and film meet without a line. A golden *paint* was tried first and looked like custard.
- **The film map** (`SomaWetMap`): one map a mesh in its own texture space, painted on the chip, a texel 0.18 cm
  at the most (`soma.WetTexel`), up to four liquids a texel; what comes over a place takes it over from what was
  there as far as it covers it. Bodies, heads that pose themselves, and what is worn (`OfWorn`: one map a garment, whether a pool wets it or loose liquid).
  Which four those are is one table for all the skin of an actor (`FFour`), and one for each garment, on which a film looks otherwise.
  What it keeps on the chip (16 bytes a texel, 40 MB for a body) is made and handed over as soon as it is laid out (`FSomaWetMapGpu::MakesReady`), not in the frame of the first drop.
  Where all of a mesh's vertices are is worked out for it by a task beside the game's thread, and the drawing thread waits for that (2026-12-31; `FSomaFluidSkin::VerticesBeside`, `soma.FluidFilmBeside`): 40 particles on a body of 20,700 vertices
  ask for as much of that as 4,000 do. The task takes along what it is worked out from. The vertices as made are read where the skin's source has them: it says what keeps them there (`FSomaFluidSkinRest::Keeps`), and for one that doesn't, and
  for a mesh that is posed here (`bOwn`), it is worked out on the game's thread as before. In the frames of `soma.FluidBeside` (above) the two together take 2.0 ms a frame off (give or take 0.2), where that alone took 1.1.
  Worked out both ways in the same frame for 3,763 skins: the same to the last bit.
- **Its pages** (`FSomaWetMapGpu::Lay`, `soma.FluidFilmPages`): where each of a mesh's materials has the whole square of the texture, and in each the left of the body lies on the right's place, mirrored, one texel stands for up to four
  places of the skin. For every 100 texels that the skin of Epic's Manny takes there are 124 more places of it on the same ones (Quinn: 120), and neither had a map. With a page for each material it is still 49 and 53; with one for each material and each way round none. Which way round the texture lies at a
  point the engine tells a material as it is (`Parameters.UnMirrored`: the sign that a vertex's tangents carry for the maps of normals, turned over where the component is scaled by a number below zero, as the pages are then, `FSomaWetMap::Turns`). So the mesh needs
  nothing new: the overlay reads its place from `WetPage` or `WetPageMirrored`, and each pair of pages has an instance of the material. A piece goes on the first page where no more than a tenth of its place is taken; what lies there on the same place of the mesh, as a shell over the skin,
  counts as fitting. The painting goes by texels and their triangles and knows nothing of pages. Laid out beside the game in about 1 s for the mannequins, and in 0.5 to 0.7 for a character of 9,460 vertices, on a cloud machine.
- **What is wet, by four threads** (`FSomaFluidMarks`, `USomaFluidComponent::Mark`): which vertices lie near the place under a drop is found on many threads, and was put on the skin by the game's
  thread alone, one after the other, since for a vertex the order counts: the liquid that comes last over a place takes it over. That took 1.1 ms a frame with 8,200 drops on one character, 76,000 marks.
  Now each vertex belongs to one of four shares, by blocks of 128, a share is one thread's, in the drops' order, and what the shares did is put together by the same order: 0.25 ms (since 2026-12-26).
  It is the same to the last bit, however many threads there are: both ways side by side in one program came out alike in 40,000 frames with 190 million marks (water, honey, glue, stretchy liquid,
  clothes, a head of its own, an animal as liquid).
- **Over the line between two meshes** (`FSomaFluidMarks::Find`): a drop touches one solid, the nearest, so of a neck and a head only one was wetted by it. Where much lies on both that is not to be seen, but at its edge a
  film could end on the line itself: a litre of glue on the neck of a character whose head is a mesh of its own came to 121 of the 128 places looked at along it, and ended on the line at 3 of those. Now the foot of what
  touches one mesh of a body (`FCloud::Body`) also marks the places of its others within reach that face about alike and lie no further off the plane of the skin there than 0.3 of a spacing and an eighth of the distance squared,
  which is what a neck bends by: not the lining of a mouth, nor what lies over the skin. The texels go by the marks and by the feet, so nothing had to be changed in how the maps are painted.
- **A pool's coat** (`USomaLiquidComponent::BringsUp`): skin that comes up brings a coat
  `min(sqrt(viscosity * max(pace, 5) / 980), CoatsAtMost)` thick, as as many particles as make it up, spread over
  the disc that skin point stands for. (One particle a point at the most left half the coat behind at 4 mm.) The
  particles lie on the skin from their first step on (`USomaFluidComponent::AddLying`): the skin takes them along as
  it does what has lain there for a while. Each is assigned to the vertex that it came up on, by the mesh and the vertex's
  number, and the next step puts it where that vertex is as the frame begins. (Until 2026-12-30 they were put beside
  the skin, with its velocity. When a character was torn loose out of a pool of glue, the legs went at 6 to 15 m/s for
  two or three frames, and thousands of particles flew on without them, up to the ceiling. Assigned to the place alone,
  and not to the vertex, dozens still did: a pool goes by the skin of the frame before, and a foot that is torn loose is 5
  to 30 cm further on by the time of the step.) Whatever is put on a surface that is not found there gets no more
  velocity than `SlipsAtMost` (below), so glue falls back into the pool.
- **A jerk** (`FSomaFluidSolver::SlipsAtMost`): a particle that lies on a solid takes on a change of the solid's
  velocity by the share `H / (1 + H)`, with `H = 3 * viscosity * dt / depth^2`. The rest is its velocity against the
  solid from then on, and that is `1500 / (1 + viscosity / 1.4)` cm/s at the most: 15 m/s for water, 5.4 for oil,
  0.3 for glue, 0.1 for honey. The part of it that leads away from the solid is reduced further, by the same measure:
  hardly at all for water, by 98 % for glue. So glue stays on a limb that jerks, and water flies off it.

## What it costs, and what is left to gain

`AGENTS.md` has the table (whole frames by the clock at 1600 by 900, M2 Max). In short, with particles
of 4 mm: 77 frames a second at 19,000 particles, 61 at 36,000, 44 at 60,000, 35 at 82,000; clothed 62 at 18,000 and
47 at 44,000. A step with 123,000 particles: 167 ms on the processor, 18 on the chip. Time grows a little more
slowly than the number of particles.

Half of a frame is not the liquid: the engine's quality level 3 is meant for 30 frames a second (level 2 for 60:
bounced light alone is 2 ms), the plainer temporal upscaler saves about 3 ms, and a hall lit by torches takes
16 ms with no liquid in it (light probes, the flames' small lights 1.3 ms, a point light's shadow).

Ideas not built, roughly by what they might bring:

- **Sleeping liquid** for settled pools that are seen (0 to 7% of a pouring scene lies still, so it pays only for pools): hand
  the chip only what is awake and a rim of sleepers with given speed and pressure; threshold about the solver's
  tolerance (0.1 to 0.3 cm/s); keep the skin's field of sleeping blocks on the chip. (What nobody sees is taken out whole: the next section.)
- Two steps a frame as a quality setting (about 3 ms at 60,000).
- Patches of 64; the separate sum pass from fewer particles on; evened normals in one pass; half precision in the
  skin's field; one dispatch a round by pipelined conjugate gradients.
- On the game's thread: helpers that linger 30 to 50 microseconds between the 50 short parallel loops of a frame
  (each loses about 0.2 ms now).
- Apple's MetalFX upscaler is not in this engine and would need a download.

## Tried and thrown out (do not try again without a new reason)

Physics: the incremental pressure correction; surface tension in the first of the two pressure solves; tension
only square to the surface; a second pressure solve for the volume alone; weighing tension by surface area;
pinning touching particles to the solid; a lower target for the volume mending; a stream packed in level layers;
a blob packed in spiral shells or on an upright square grid; `TempLike`.

What lies on a solid put where that has gone all at once, ahead of the frame's steps: it cut through whatever was drawn out
between something that moves and liquid that stays. Honey lifted out of a pool at 30 cm/s parted at 1.8 cm and between two plates
at 1.7; taken along a step at a time it holds to 8.9 and 8.1 (particles of 4 mm, two steps a frame, mean of six packings). Between
two things that both move away it is no different (7.9 and 7.1 cm).

The determinant of that 3 by 3 worked out from the sum of all that holds a particle. Where one neighbour holds it 100,000 times as hard as the
rest does (two of a thick liquid that lie pressed together, a mouth that lets out threads of one particle's width) it has lost all its digits, and came out below
nothing in 4,525 of 20,000 cases. On the chip such a one was left out, here it was mended the wrong way.

Whether a crowded particle lies at the surface, asked only of the 40 it keeps. Liquid that something pulls on held as long as it was no more than two
or three times as dense as at rest. Squeezed to four times, which every landing in long steps does, some deep inside had a way out among those 40,
the pressure was let go there, and within six steps the whole lump had fallen into those places, a hundred times as dense, and stayed so.

Of more than 40 in reach the 40 nearest, kept only where either keeps the other: right for the few that a jet crams, where it was found. In
liquid that lands in long steps a third of all lie so, a hundred and more in reach of each. There thousands were left with none next to
them, fell through each other, and flew apart at the pace the solve gave the last few that still had one.

The push on a solid from the pressure at it (`sum_w Through * p` over the area): 1.4 to 1.6 times what an orb had brought. The
pressure's share of a particle's speed is made for the liquid to keep its volume, and is not to the last bit what one
particle hands to the next where it falls off as steeply as in a blow.

Taking a skin that nobody waits for along (`Taken`) by undoing all that a vertex's bones had done to it, as one matrix, and doing it anew as they are now. Where a
joint is bent or twisted so far that they all but cancel each other out there is nothing to undo, and what stood in for it left a mitten 26 cm off in one frame
of a sprint. And letting it go on besides by what it had been off a frame before: over soft flesh that is up to a sixth nearer on average (0.027 cm for 0.032), on hard
plastic a fifth further off, and the worst places are half as far off again or twice as far (10.7 cm for 7.4, 3.0 for 1.6).

Against pools that swing by themselves ("Nothing late"): crowded particles parted more firmly (0.4 to 0.7 of the volume's error
mended a step and not 0.2, or pushed apart 1.4 times as far), with which shallow pools lie still and one 5 cm deep of 5 mm
particles boils for good at 4 to 10 cm/s; a crowded surface that weighs more; one more pass for what the rounds leave; rounds that
go on for longer; the surface led without a bound (a ripple of 6 cm was down to a fifth in a fifth of a second), led half as far
(a pool of 8 mm does not come to rest) or by a rise evened out over 0.03 to 0.1 s (kinder to ripples by a third, and the hardest pools
do not quite come to rest); only one of the two pressures begun ahead.

Against deep water that does not come to rest ("Deep water in long steps"), in tanks that a stream had stirred: a share of the corrections counted as
speed for every particle (comes to rest in long steps, but at 240 steps a second water 5 cm deep then moves at 4.0 to 5.1 cm/s instead of 2.2 to 3.1); an open
direction that counts only if it is open for the neighbours too (comes to rest, but a coat of oil on a limb that stops dead at 3 m/s splashes 66 cm high instead
of 12.5); only the loss of the speed that the corrections have undone, or only the limit for the movement relative to the neighbours (with either alone water 14
and 20 cm deep does not come to rest); that loss at any depth (comes to rest, but shallow water that swings from side to side is damped three to six times as
fast), or a quarter of it (hardly slower); both of them at the surface as well (puddles do not come to rest); more rounds for the pressure, or a finer answer.

Numerics: tolerances as loose as 0.1 and 0.2; a tolerance relative to a particle's own speed; ending the rounds
by the average error; a looser viscosity tolerance where a step changes a particle's speed by much; conjugate residuals for
the pressure, which are deaf to what has no answer (a pool 16 cm deep boils by itself at 250 to 300 cm/s, for what they leave over is
spread otherwise); starting over from the last step's pressure where the rounds run away (a small tank that is shut stays wild); a stride of 6
or 8 widths as the default (a splat spreads a tenth and a fifth less); a ring of neighbour patches kept at work.

Speed: fewer skin points for the liquid (clothes show wet by vertex, and it gained 1%); eight reads at once; four at
once in the set-up passes; one flat loop over a search's rows; 64 or 128 threads for each particle that meets others
(32 were best or as good in six scenes, a spray of water and 74,000 particles among them), and 32 for each crammed one
(64 are better); having a particle look at up to 32, 64 or 128 others by itself before it is written down; 11 worker
threads; cells of the skin wider than a particle in play; marching light's way with a second pair of texture coordinates. In the
skin's field: each thread going through only the parts that reach its own points (all threads reading the same part at once is
quicker than each its own), the next parts read while the last are summed, a short way for blocks with few parts, what is
shared packed into three quarters of the room.

Looks: honey's film as golden paint; a liquid's own colour in a pool's rim to mend glue's white slick (it comes
from elsewhere in the pool's material).

A skin round a blob (`USomaBlobComponent`), before the pull toward its own middle: springs between the particles that lie bare (`Springs`: it creeps, folds and is torn by its own weight), and a surface as taut as that takes (`Coheres` far
above 1: at sixty steps a second it sheds drops by the hundred).

Other methods looked at: SPlisHSPlasH (built and run on the ball test: no stream from the bottom either); FLIP
Fluids (a grid solver: the first sight of one necked strand with no rule in it, and far from real time; dropped
for the game); PB-MPM. No drop-in for Unreal was found. He et al. 2020 (https://arxiv.org/abs/2001.09421) and
PeriDyno (https://github.com/peridyno/peridyno) were the published starting points for the pressure that also
pulls.

## How to check a change

**With what comes with this plugin**, in any project, on Unreal 5.8 and 5.9 (`--unreal` says which):

1. **By itself, in a few minutes**: `python3 Tools/try.py` builds the plugin in an empty project and runs its five tests there, on the processor. `python3 Tools/try.py run --in <a project>.uproject`
   runs them in one that has the plugin and has been built, which takes a few minutes. If another plugin there puts a class of its own in the place of this one's (`SetClassToMake`), that is what they try. Each says what it found in words, and what is wrong.
   - `SomaFluidTextbook`: the solver by itself, against what is known of liquids, in some seconds. What it said on 2026-12-25, on a Mac:
     honey (4 mm) in a box went 0.03 cm in the last of 5 seconds, water (5 mm, 2.9 cm deep, one step a frame) 0.09 cm in the last of 14; a coat of honey 6 mm deep ran down a wall at 0.95 of the exact speed;
     a drawn-out drop went round by a surface tension of 64 where 60 is asked for; a ball of 5 cm, shot at a wall at 2.5 m/s, lay 11.6 and 7.5 cm wide at viscosities of 10 and 100, where real ones lie 11.2
     and 7.1 (Roisman 2009: `Dmax/D = 0.87 Re^(1/5) - 0.40 Re^(2/5) We^(-1/2)`); a stream of honey of 3 cm3 a second (2 mm) was 0.40 cm thick 3 cm down, where it has to be 0.37, and hung together for 5.3 cm.
     (With 3 mm it had been 2.8 cm, and with 1 mm 8.5: a strand is whole for as long as it is one and a half to two particles thick.)
     Since 2026-12-28 it also measures the following (numbers from Linux, Unreal 5.8.4). A tank of water 18 cm deep (particles of 10 mm, 40 frames a second, one step in each) into which a stream falls for one second: a mean
     speed of 1.7 cm/s in the fifth second (at most 3.0 allowed). Water in a shaft two particles wide: 2.1 cm/s (at most 3.3 allowed, because the walls disturb it). The number of steps in a frame: one if a few quick
     particles come to water at rest, two if many do (`MayBeQuick`), and seven for a particle so quick that it could pass through something thin (`MostHops`).
     Run this one after any change to a step, and look at the numbers, not only at whether they are still within what is allowed.
   - `SomaLiquidTry`: each thing that a game can do with liquid: a pour, an orb, a pool, a character, a spout and a drain, a landscape, a ball that bursts out of a pool, what a metal is drawn in, upright pools (a gel that something comes out of, water whose rings run out and whose own drops fall back into it, an oval one), cold on pools and on what falls on a floor, and a thick coat along the hard edges of a mesh.
   - `SomaRestsTest`: what lies at rest and is put away, and what brings it back.
   - `SomaBlobTest`: a blob in a skin, at two sizes of particles and at 60 and 30 frames a second.
   - `SomaMeltTest`: something solid that melts (`USomaMeltComponent`), and the ground on liquid that has set (`USomaFluidFootingComponent`).
2. **The graphics chip against the processor**: `python3 Tools/try.py chip` (with `--in`, or in the empty project, where Unreal compiles its own shaders the first time) runs `SomaLiquidTry` with the liquid on the
   chip, and every 17 frames one step is taken both ways from the same liquid (`soma.FluidGpuCheck`). On Windows it has not been run. In the empty project on Linux, 2026-12-25, where Mesa's lavapipe, a processor, stood in for the chip
   (Vulkan, shader model 6; 40 min, most of them Unreal's own shaders): 159 steps of up to 11 574 particles at most 0.000005 cm apart on average, and no particle more than 0.001 cm. On a Mac, in a larger project, the same day: 152 steps of up to
   11,574 particles, at most 0.00007 cm apart on average, and the furthest single particle 0.08 cm. On average they may be 0.001 cm apart.
   In a game the same comparison is there with `soma.FluidGpuCheck 7`. Where something is pushed it has
   a line more, "the pushes here and there": how far apart the two are at the most, and what all of them come to; a
   hundred-thousandth of that in most scenes, and 0.002 of it where water strikes hardest. (There single particles come a cm or
   two apart in the frame, and so they do on the processor alone if each is first set off by a millionth of a cm: it is
   rounding, and no fault.) Where something springs back there is one more, "the strands here and there": how far they are drawn
   out, 0.0002 apart at the most where that is some hundreds, how much of them holds and how far each has strayed. (A crowd in which some have more
   than 256 in reach comes out unlike: there the processor stops looking and the chip does not.)
3. **Names**: `python3 Tools/unity_names.py`, before a new file or a new helper goes in: whether two files of a module have the same name for something of their own, which breaks a build in which Unreal compiles
   them as one. The build is `-Werror -Wshadow` (when it fails, read the lines under the error in the build log: they show the very line).
4. **Looks**: after a change to a look or to `SomaLiquidLooksCommandlet.cpp`, `python3 Tools/try.py looks` writes the materials again. The first run after it compiles shaders and shows no liquid for a second or two.
5. **What a frame costs**, in the game itself, at the size it is played at and with nothing else running: `soma.FluidTrace 1` writes once a second what each part took (`fluid t=`), and "Soma fluid" in `stat gpu` is
   its share of the chip. Read it second by second: if every part on the processor doubles part way through, something else on the machine took the cores, and the run says nothing. For comparing: 36,000
   particles of 4 mm on an M2 Max at 1600 by 900 with high settings, three steps a frame at the most: 61 to 62 frames a second (2026-12-24). What a step's parts took there before and after that day, in ms: a jet of
   honey with 26,000 particles 3.7 and 2.0, with 5,200 3.6 and 1.6; 49,000 and 74,000 particles of 3 mm in a dense
   crowd 21.7 and 8.6, 22.8 and 10.2; water poured into a tank, 31,000 particles, 2.8 and 2.0; water off a ball, 2,500,
   1.2 and 1.0. In a game the same parts take some 1.7 times as long as by themselves.

**In a game that uses it**, with bodies, clothes and levels, there is more to look at. Never build or edit a shader while the game runs, and run what measures time alone:

6. **Long and uneven frames**: 14 to 30 of them a second with a stall now and then, while things land in the liquid and it is pulled at. What crushes liquid is a landing or a pull in long steps, and nothing of it
   is to be seen at an even 60 frames a second. In `fluid t=` (`soma.FluidTrace 1`): `densest` over 6 for long is a lump that is crushed, `fastest` at 1,200 to 1,500 one that bursts.
7. **Near a body and what it wears**: a little liquid should cost little, whatever is worn. `soma.FluidRoom 2` goes by one box round all of the liquid and marks in it what 1 would have left out: with
   `soma.FluidTrace 1` a line `fluidr t=` says how often a drop came within reach of such a point, in any look of any step (on a graphics chip: where it is after the steps), which has to be never.
   Where drops go fast is where it would show first: a ball that flies through a stream into a body, stretchy liquid on somebody who walks off, a puddle that was put away and comes back as somebody walks in, a jet, an orb.
8. **The same liquid as before a change that should make none**, near a body too: the same scene with each version by itself, and then what the liquid says of itself every second (`soma.FluidTrace 1`)
   held against each other, without the times. Nothing may differ, to the last digit. Two things are chance in a game, and have to be kept out of it. What a run of the game does for the first time comes a frame
   sooner or later, by the clock, and the very first time is never quite the same again: so have each scene play twice in one run, and go by the second. And a body that much liquid or a
   hard blow acts on goes a little otherwise each time as long as the game works on several threads (from the first blow on hardly a line is the same, of one version against itself): `-onethread` has it work on one.
   `soma.FluidRoom 0` and `1` are such a pair.
9. **How far off a skin is that nobody waits for**: `soma.FluidSkinWaits 2`. A frame later, when each place that the liquid had is worked out, the trace holds the two against each other
   (`fluidw t=`): all told, and off the surface alone, which is what a drop would be sunk in or hang over it by.

**Without Unreal and without a graphics chip**, for whoever has only the source (2026-12-24): the solver, `SomaFluidOnChip.cpp`,
`SomaFluidGpu.cpp` and the shaders build into one program with a few hundred lines in the engine's place, and the shaders run on a chip in
software (slangpy on lavapipe): the same frame both ways from the same liquid, in every scene one can write. That is how the
push was checked; 25 pieces of its shader were also spoilt on purpose, one at a time, and the comparison noticed every one. So was
what springs back, with 28 pieces.
DXC compiles all passes and says how many buffers each binds (31 at the most on Metal). What it cannot say: whether Unreal's
own compiler and Metal take them, and what a frame costs.

## What to expect of real liquid (for judging a take)

- A coat on an upright wall runs at g h^2 / (3 nu): about 327 h^2 / nu cm/s. A draining film is
  h = sqrt(nu x / (g t)) thick: oil on a chest 0.7 to 1.4 mm; honey of 200 cm2/s a minute after pouring still
  1.8 mm at 10 cm from the top and 5.8 mm at 1 m. Real honey never leaves only a hair's film within a game's
  times, which is why its film on skin is golden.
- Honey's meniscus at a wall is about 0.32 cm. A coat held up by a turning ball is about sqrt(nu v / g) thick.
- A strand thinner than 1.5 to 2 particle widths breaks up. Water on a 10 cm ball is really a film of 0.3 to 1 mm.
- Surface tension: `Coheres` 1 = 109 cm3/s2; honey 0.55 = 60 (real: about 50); the game's water 0.16 = 17.4 (real
  72). Viscosities: water and pearl 0.01, oil 2.5, syrup 50, glue 67, honey 200 cm2/s (real honey is nearer 70:
  the preset was set on the solver before, which ran several times too fast, and has not been judged again).

## Liquid at rest is put away

`SomaFluidAway.h/.cpp` (`FSomaFluidAway`), experimental, since 2026-12-25. Nothing in the equations knows of it: it takes particles out of the solver
with everything that is kept of them from one step to the next (`FSomaFluidSolver::Gives(Which, To, By)`: place, speed, both pressures and their drives, what they touch
and where on it, how far its strands are drawn, age, how long they have lain) and puts them back. What is back goes on from the pressure that it had, so it does not have to settle again.

- **Two kinds.** What nobody sees (`bRestsUnseen`), whether it lies still or pours on; and what lies still, seen or not (`bRestsSeen`), which is drawn on as it lies.
- **Who asks.** The component, at the start of its tick (`Asks`: what has to be back), before what is solid is looked for, so that what comes back finds
  its floor; and at the end of it, four times a second (`Goes`: what may go). It ticks after the cameras, so it goes by the picture that is about to be drawn.
- **Whole pieces.** The world is laid out in cells of half a metre, and what lies in cells that touch is one piece. It is all away or all awake: with half a pool taken
  away the other half would run into the gap. Still pieces of under 400 particles go together, so that a floor full of drops is not a hundred meshes; 48 still pieces are drawn at the most.
- **Never:** what somebody is near, what is held or touched by what physics moves, an orb in flight, and the drops of a liquid whose film dries (`FSomaLiquid::FilmDriesIn`, a shower's): they
  dry up as the film does, and that goes by what is worked out.
- **What nobody sees goes** once it has been so in five looks one after the other (a second), with as many particles as at the first of them (to a fiftieth) and in the same cells (to a tenth), if
  it goes 5 cm/s on the average at the most or some of it is in a spout's pipe: a stream is never still, but it is the same from one second to the next. What still fills, spreads or falls waits.
- **What lies still** is told by how the liquid went over two seconds of its own time (`SomaFluidWentOf`, worked out beside the game). In each place of a grid of a particle's width it is added up how much
  liquid there was then and is now, spread over four widths; what a place has gained or lost, against the most there is round it, is how far the outline has moved there. Still is: nowhere faster than 3 mm a second, and no flow
  faster than 1 cm a second. **Not by the particles' speeds:** in a pool at rest they stir by a few millimetres a second for ever, and a drop that creeps down a wall goes no faster than that, but
  the pool's outline stands and the drop's does not. Seconds until it is so, for two litres poured on a floor (4 mm): water 6, honey 7, oil 12. On a slope of 5 degrees oil never is, and glue not in 20 s.
- **It must not be seen to go or come.** What goes is given a skin of its own by a run of the chip with no step in it, on the same grid, from exactly the places that were drawn last; the
  skin of what stays is made anew in the same frame. Coming back is the same the other way round.
- **What brings it back:** see the table in `AGENTS.md`. For what nobody sees, going takes more than staying away (three metres from the picture and not one and a half), so nothing goes to and
  fro at the edge. Once something has stirred it, it stays for three seconds longer.
- **How soon:** a body's box reaches as far on as it goes in a fifth of a second, a loose thing's as far as in three frames, and the liquid that is awake as far as it goes until the end of the steps after the next. So what flies in finds it awake.
- **What is solid beside it** is remembered as it stood when the liquid went. What moves is asked for its place in every frame, which is cheap. Whether something new stands there is looked for round
  one piece in every fourth frame, which is not. Something that is gone without having moved is let be while nobody sees the liquid: a part of a level that is streamed out takes its floor along.
- **A spout** whose pour is away stands still: nothing comes out of it, and its clock waits. Once anything about it changes it wakes the place, so what is in the air when it is
  turned off falls as it would.
- **Room.** What is away counts toward `MostParticles`, but for `MostAtRest` of it. When it wakes, as much more than `MostParticles` may be awake as came back, until it rests again: else liquid would vanish because somebody walked up to it.
- **To see it:** `soma.FluidTrace 1` writes a line `fluida t=` once a second: how much is away and in how many pieces, what came back and why, why the rest is awake, and what it took; and a line `fluidr t=` whenever a still piece goes or comes. `soma.FluidAway 2` takes it that no player
  sees anything, for tests where nothing is drawn. `SomaRestsTest` (`python3 Tools/try.py run`) tries all of the rules above in an empty world.

## Liquid that dries up

`SomaFluidDrying.h/.cpp` (`FSomaFluidDrying`), experimental, since 2026-12-25. Nothing in the equations knows of it either. Two numbers are kept of each particle (`FSomaFluidSolver::Shows` and `Dries`):
how much of it is still to be seen, and how much less in a second. Only the drawing goes by the first; when nothing is left of it the particle is taken out.

- **What is drawn.** A particle that is half gone counts half in the skin, both as a drop and as its disc of a thin layer, which stays as wide and lies half as thick (`FSomaFluidSolver::Shape`; `SomaFluidShape.usf`
  has it from `CarriedOn[k].w`). So the skin sinks, and is gone first at a film's edge, where there is the least of it. Taken out one by one by chance, as `DriesIn` had it until
  then, a puddle fizzes: a hole opens and closes again wherever one has gone.
- **When each goes.** What is picked is laid out in columns two particles wide. A column that is no deeper than three particles dries all at once; a deeper one from the top down, three particles of it at a
  time, so that a heap grows less and its middle doesn't turn to froth. Each takes 0.6 to 1 of the time there is, the less the fewer lie round it, and no two quite as long.
- **What `Dry(Patches, Seconds, Most)` picks,** where less is to go than there is: the barest first, by how many lie round them, a little blurred. Else the edge would go in rows.
- **What lies at rest** can't sink as long as it is drawn as it lies. What is to go of it is marked where it is kept, and the piece is back in the next tick, where it dries like the rest (`FSomaFluidAway::Wakes`);
  a piece of which anything dries doesn't lie still. That is some four to six seconds of all of that piece, so what wakes one for room takes a tenth of all there may be besides. What nobody
  sees is taken out where it is kept (`TakesOut`).
- **Patches** are cubes of the world with waves for upright sides, so that what is left beside one that has dried ends in no straight line. They lie half a cube off the round heights, for a floor lies at one
  more often than not and would be the border of two.
- **Room.** `MakeRoom` has what lies too much dry in 0.75 s, and, while more comes in, up to eight times as quickly the nearer the liquid is to 0.97 of `MostParticles`: a jet of 1,500 particles a second in a room of 2,500 has what lay there
  sink away in a tenth of a second. Above that what comes too much goes at once, first what has dried the furthest. While steps are on the graphics chip
  nothing can be taken out of the solver, so `MakeRoomFor` promises the room (`RoomToCome`), and it is made as they are taken up and what was poured meanwhile comes in.
- **What it costs** (one core of a cloud machine, outside the engine, 2026-12-25): to go through 14,000 particles in 88 patches 0.45 ms, to have some of them dry 0.26, and 0.02 in each frame while they do; for 8,000
  in 55 patches 0.25, 0.16 and 0.01. The budget does the first two four times a second. Not in it: whether somebody's pull holds a particle (it dries for nobody then), which is asked
  of all of them, and in every frame by the component too. `HeldBy` goes through every rod of the pull for that, 2.2 ms for each look of the budget while a creature made of liquid lay on somebody.
  `FSomaFluidHolds` (`SomaFluidHolds.h`) asks the rod first that held the one before, and nothing at all outside the pull's box: 0.3 ms, and 0.04 a frame where it was 0.3 to 1.1.

## What is struck out of a pool

`Source/SomaLiquid/Private/SomaSplashSheet.h` (the reckoning, without the engine) and `SomaSplashComponent.cpp` (who goes in, and the drops). A pool is a surface that carries waves, so what leaves it has to be
worked out from what goes in and what comes out. Each shape of whoever does is taken for a rod with round ends.

**Who, and where they were a frame ago.** Each pool looks in every frame who is at its surface, a metre round it, or as far as somebody comes in that frame at 20 m/s (`LooksAtSurface`): one question to the physics scene for each
pool, 5 to 10 microseconds. (Until 2026-12-27 pool and splash each looked twice a second, 2 and 3 m round. What was let go close by, or came faster than some 6 m/s, was through before either knew of it, and made neither ring nor
splash.) What a rod does to the surface is worked out from where it was to where it is. Where it was is where it was seen in the last frame. Only what physics moves is known better: seen for the first time, or further off than
20 m/s would have it, it was where its own pace says. Anybody else who is that far from where they were has been put there, and cuts nothing. What has gone all through the surface within one frame is told to the pool as its
middle came through, or it would leave no ring.

**Going in**, or along near the surface:

- **How much.** What the rod's sides push aside a second, from the waterline down to as deep under it as the rod is thick, goes up right beside it. What it pushes aside deeper than that only makes the surface
  swell, and that is the waves' part. (Sixteen places round the waterline, four layers down; a rod whose widest is under already throws nothing there.)
- **How fast.** As the surface rises beside a flat plate that strikes water: `w / E (1 / sqrt(x^2 - 1) - asin(1 / x))` at x half widths from its middle, E = pi / 2 for a round one and nearly 1 for a long
  narrow one. That has no end at the edge itself, so no drop leaves faster than the sides push, and nothing rises higher than what has fallen in came from.
- **The column.** Where a rod went under, a hole is left that closes from its sides some `2.1 sqrt(R / g)` later, and what meets there goes up, at 0.65 of the pace that the rod struck with and slower after. Holes that touch
  are one. None rises where somebody still stands or floats, nor out of a thick liquid. (Begin and pace as measured for balls: https://arxiv.org/html/2412.16508v2; how wide and how long it rises is by eye.)

**Coming out**, which takes liquid along in three ways:

- **What lies over it is lifted.** A ball that comes up from the deep has 0.34 of its radius of liquid over its top as that gets to the surface, a rod across its way 0.69 (the flow round either, far from any
  surface; measured over cylinders pulled out of water: 0.3 to 0.6 at 0.1 to 1.3 m/s, https://arxiv.org/abs/2406.16445). That layer leaves it where it breaks out: its underside as the liquid at the rod's face goes,
  which is more and more outward down its sides, its upper side straight up. So it opens into a crown.
- **What is beside its skin is drawn along** by friction, as thick as a plate drags with it that has gone as far. It goes with the thing, lagging a little, and rains off.
- **The tail.** The liquid close behind anything blunt goes along with it, and goes on when the thing is out. How long that stream is follows from its drag on the way up, with a coefficient of 0.5: 0.8 of the way that it has
  come through the liquid, and less of a long one. (That an animal that leaps out of water draws up a column that grows and then breaks, and a large one's mostly as spray: https://pmc.ncbi.nlm.nih.gov/articles/PMC6451394.
  How wide it is, and how it narrows, is by eye.)

**Both:**

- **Thick liquid** leaves `H / (H + 100 nu)` of that, H the pace times how wide the rod is and nu the viscosity in cm2/s, at the root of that share of the pace: all of water, a fifth of honey for a leg that comes from 1 m
  up and a third for a trunk. (By eye: nothing measured was found for it.)
- **As drops.** Up to four deep from the edge outward (what is pushed up further out only heaves the surface), each strip of the edge one behind the other as liquid leaves and not by chance.
  They leave as out of a pipe (`AddParticle` with `LeavesIn`): a pool takes in at once whatever is under its surface.
- **How it tears** (`FSomaSplashTears`): one law for the crown, the tail and the column. What leaves side by side goes nearly alike, but never quite. Each drop's way is changed by a field that hangs on nothing but the place
  on the surface and the time, smoothly, with pieces four drops wide (w) that take `0.4 sqrt(w / g)` to leave and smaller ones within them: by up to `0.8 sqrt(w g)`, and never by more than 0.4 of its pace. So as a sheet flies
  parts of it run together into strands and knots, others part, and the loose liquid does the rest. Where less is to leave than would fill it, what leaves lies in strands of such a field, where two crumpled sheets cross, and is
  never more than 0.65 of it. The four numbers are by eye, held against somebody who walks and runs into a pool, out of one and through an upright one, in the liquid's own solver outside the engine.
  Until 2026-12-26 the rim was cut into fingers and the layer went up to six drops deep. That came out as a ring of some ten lumps, however fine the drops, for a layer as thick as that flies as one: of what somebody
  threw up who walked into a pool, two thirds were in pieces of more than 150 drops at one moment, and still a third 0.2 s later. Now it is two fifths, and then none. A pattern drawn for each layer by itself changed nothing of it.
- **It doesn't look at how deep the pool is**, only at how deep the rod has been. Whoever comes up through the floor of a shallow one draws after them what they would out of a deep one.
- **The surface** is the pool's own (`USomaLiquidComponent::GoesThrough`, which it is told by). Beside a long thing that goes through it the liquid goes the other way, as fast as the thing close by and slower by the square of
  how much further off it is: down after what comes out, up beside what goes in. It is moved as far as something that fast rises against its own weight, up to 8 cm; faster liquid is what flies.
  A thick liquid is heaped up to 1.6 times as far. What flies leaves the surface where that stands, but the same push has lifted it so far already: from a heap it goes no higher than it would from the level at rest, and what
  wouldn't get over the heap is in it. Until 2026-12-27 it left the top of the heap with its whole pace, which counted that rise twice. Of the box of 30 cm that falls 2 m (`SomaLiquidTry`) honey then went 0.46 as high as
  water in a project without physics sub-steps (0.41 to 0.58 over fourteen falls into each), where the share above has it at 0.42. Now it goes 0.38 as high (0.31 to 0.43 over seven).

**Not by the loose liquid itself.** A ball dropped into a tank of particles of 1 cm throws next to nothing at 3 to 5 m/s and nine times its own volume at 7, as soon as it goes further than its radius in a frame: that says more
about the frame rate than about water. So nothing here has been fitted to it, and nothing should be. What it was held against is what is known of real water: that a ball's splash rises from where it struck and no
higher than it fell from, the pace of the column, and how much lies over what comes up.

## Known faults and loose ends

- **On Unreal 5.9** it has been drawn once (2026-12-24): a
  stream on a ball in a bare room. The shaders compile there, the liquid runs on the chip, and chip and
  processor are 0.00006 cm apart with no round different. What `Tools/try.py` runs, somebody whom liquid wets and
  pushes among it, is right there too (2026-12-26), without a renderer.
- In a packaged game, on 5.9.0 for Linux with shader model 6, it is worked out by Vulkan's compute shaders as well: by
  a processor that played the graphics chip, in the test of all parts (2026-12-25). How fast it is there nobody knows.
- Not run: Direct3D 12; Vulkan on a graphics chip of its own; play by hand; a window on the screen; the level's own meshes
  under liquid since the last changes; `soma.FluidGpuWaits 1` since the frame's order changed; leak checks with
  the pressure first.
- Drawing: a pale band about 1 cm up a wall where deep liquid stands against it; no skin on the side that lies
  against a solid (seen through glass); a pool of glue is white round a body in it (the pool's material, older
  than this solver); a small dark hole near a coat's lower end at 5 cm2/s; single grains that come off thin
  strands.
- **Nothing paints a film on the level or on a prop.** Liquid there is drawn only where its particles lie closed,
  down to about a millimetre: water and pearl run off a post as drops and leave it dry, and oil's coat on one breaks up
  into patches as it thins. Wider discs for sparse particles only put it off: at 4 mm a disc
  that reaches as far as a particle knows its neighbours lies closed down to half a millimetre. What would mend it is
  a map of what is wet in the world's own space (cells of a few millimetres in hashed blocks, painted on the chip
  from the same feet as the bodies' maps) shown by a decal, which goes on any surface of a level. Not built.
- **Wet cloth** gets no darker by it, and hangs as it did dry.
- In the bare room at 2 mm the chip's time jumps from 26 to 41 to 54 ms after second 16: not looked into.
- A few crumbs fly off at the neck as somebody sets off with honey on their head.
- **What it pushes with** (`PushOf`): force that goes through the liquid from one solid to another is not in it (somebody pressed
  against a wall by a crate through a gob of honey); nor the pull of glue; nor what lets things float; nor what lies on a
  cloth over a body. Liquid deeper than 6 spacings on a part weighs on it whatever `CoatWeighs` says. Triangles of a
  level or of a mesh get no number (a thing is told of by its collision's shapes). A blow comes out up to a quarter harder at 30 frames
  a second than at 60, because the body gives way only from one frame to the next. The other side of that: the liquid's step takes a part to be as heavy as a
  house and to go as it went a frame ago, so a part that is lighter than its coat, brought all the way to the coat's speed, swings against it with a period of four frames, and strands
  feed that. `FSomaFluidPushes::Gives` therefore tells a coat (`Coats`) from a blow. Two other ways were tried and thrown out: a set share of the way in every frame, for everything (0.35 stood in
  the jets but halved a blow of quicksilver on the chest, 107 to 61 kg m/s, where 240 frames a second give 103); and leaving out what comes back of the part's own change of speed
  (unstable as soon as the coat is much heavier than the part). To have it right would be to solve the two together within the step.
- **Small ripples on water die too soon**, and about three times as soon since "Nothing late" (2026-12-24) as before it. In water 2.9
  cm deep, particles of 5 mm, 60 steps a second, waves 24, 12, 6 and 4 cm long die down at 0.27, 0.68, 1.8 and 3.3 a second (one of
  6 cm is down to a sixth after a second), where it was 0.08, 0.30 and 0.78 and the one of 12 cm grew; at 120 steps a second at 0.43, 1.0,
  2.3 and 3.7, where it was 0.27, 0.38, 0.73 and 1.3. In real water it would be 0.02 to 0.05 (reckoned). How far a splash goes does not
  show it.
- **What springs back, where it lands hard in long frames:** a drop still leaps out now and then, higher than it came from (4 of 120 landings at 15 to 20 very uneven frames a second;
  it was 15 until the turn of what lies round a particle was handed on as how far it takes a thing sideways, `StrandTurns`, and no longer as its tangent, which has no end). Tried beside that and left
  out: a bound on how far strands are drawn in one step. 2 of 120, and strings a tenth shorter.
- **What springs back:** a thin layer of it that is pulled apart (9 mm lying over two boards) parts at 3 to 8 cm, where honey does at 2, and
  not at the 23 a gob of it goes between them. Nothing in it is thinner than a particle: the last of a string is a row of single ones. Of 24
  strings out of a pool, with the ball set down a little differently each time, one parted at 7.5 cm and the others at 11 to 16.5.
- **While a tank of water is itself moved up or down** faster than a fiftieth of a particle's width a step (0.6 cm/s at 5 mm), the
  surface's part of "Nothing late" is at its bound all over and calms nothing: it could rock for as long as that lasts
  (reckoned, not tried).
- Honey from a pool at 4 mm is 54,000 particles: nearly all of play's 60,000. On a character at 1600 by 900 that is 40
  to 48 frames a second while it stands up and walks out, and 57 to 64 once it stands (chip 10 to 14 ms).
- Glue joins nothing by itself: what comes of how sticky it is, is for whoever has the bodies (`AGENTS.md`).
- The film materials have not been tried with Substrate on.
- **The engine draws its water before its fog**, and lays the fog over it from the eye to its skin. What is seen through it has none. That is right for liquid that lies on something. An animal of clear liquid, or a stream, that has a misty room behind it was a dark patch with the stones behind it
  too plain. `Shaders/Private/SomaLiquidMist.ush` adds what lies between the skin and what is seen through it: the engine's own height fog and volumetric fog (`HeightFogCommon.ush`) at both depths, `T = T(behind) / T(skin)` and `L = (L(behind) - L(skin)) / T(skin)`. What is behind counts `T` times
  (`ColorScaleBehindWater`; nearer than 50 cm the engine lets less of that through, and there is little fog in that), and `L` is added to what the material gives off, through as much of the liquid as what is behind is seen through. Pools have none of it: between their skin and their floor is liquid and no air.
  Leave Unreal's own setting for it off (`r.Water.SingleLayer.UnderwaterFogWhenCameraIsAboveWater`, 0 as it comes): it lays all the fog between the eye and what is behind on that, and then what is before the skin is there twice. A wet film on a foggy floor was a pale sheet with it.
- **The engine takes the mirror image off its water over the last 50 cm before whatever is behind the surface**, so that a shore has no edge (`ShoreOpacity = saturate(DeltaDepth * 0.02)` in `SingleLayerWaterComposite.usf`, 5.8: a fixed number). A lamp's glint stays, what is round it goes. A clear liquid hardly shows that. A metal has nothing else to be seen by:
  a puddle of quicksilver was dull, and whoever stood in an upright pool of it a black shape. So a look with `Metal` over 0.5 is drawn as a solid metal in the engine's ordinary shading (`M_SomaLiquidMetal`, `M_SomaLiquidMetalPool`, and `M_SomaLiquidWornMetal` for a creature's skin; `USomaLiquidMaterials::MaterialFor`), which also spares it all that the engine's water costs beside that.
  What lies between a metal and a liquid that is none (`USomaLiquids::Between`, for what turns from the one into the other) neither material draws well by numbers half way between theirs: it was a metal as dull as the other is pale, or something clear with a white skin that had holes in it. So
  since 2026-12-27 it goes by way of black glass (`SomaLiquidLeavesMetal`). The metal's colour falls to 0.04, which is what glass throws back of the light that falls on it straight on; there the other one is opaque and black, which looks the same, and from there it clears up. Its own colour comes
  back only as fast as that colour times how much of it shows grows evenly: if the colour itself does, there is a pale film half way. Drawn as one body (`bDrawnAsOne`) two such liquids are still mixed by their numbers. So are strands
  or drops of two or three points of the picture (`USomaLiquids::MixLooks`): they show no more than a colour, and as black glass they are gone in a dark room.
- **The engine lights the inside of its water by the sun and by what comes from all round, not by a lamp** (`EvaluateWaterVolumeLighting` in `SingleLayerWaterShading.ush`). So a cloudy white
  liquid that is to be white by torchlight has to show enough of its own colour (`Shows`), which a lamp lights on the side it shines on. What comes through to the other side of whatever hangs or flies
  in the air is added by `Shaders/Private/SomaLiquidLamps.ush`, for each lamp that the engine lists for that piece of the picture: how much gets in round there (all of it from a little past the side on, a
  third where the light just passes by), and how far it has come, in something round as thick as `Said.x`, from where the lamp's light ends on it (0.7 of its thickness at the most). Light is thrown on mostly
  forwards, so 0.4 of that way counts (w). Of what gets in, `exp(-Dark w) / (1 + 0.75 Cloudy w)` comes through, and what comes out at all is what the liquid throws well aside,
  `1 - exp(-(1 - ScattersOn) Cloudy d)`: Cloudy is the most of its `Scatters` and Dark the least of its `Takes`. So a stream of alabaster with a lamp behind it is white, a little brighter at its edges, and clear water or black oil has nothing of the
  kind. `ScattersOn` is 0.84 for alabaster and 0 for all others. With 0 one or two centimetres of it, such as a splash on a leg, gave 0.52 and 0.59 of what falls on the far side, more than a whole
  jet (0.49 for all that is four thick and more, which is as far as d is looked for), and nothing could be made out in them from behind; now it is 0.12 and 0.19, and 0.24 for the jet. It is in the liquid's own colour, veins and all (tinted by the way through as well, honey was red with a torch behind it). A vein lets 0.4 of it through (`SomaVeinLets`): where a lamp makes the stone so white that the
  picture hardly goes any higher, veins of their own colour alone were pale bands. The coat on a body and what lies on something have none: no lamp shines through what is behind them. It asks for no shadows, as the engine asks for none on its water without virtual shadow maps.
- **A clear drop is a lens, and what is seen of it is mostly the lamps behind it.** Clear water has nothing of the light above, and the engine's water shows what is behind it as through a pane. So drops of it were flakes of whatever they had of a colour of their own: grey ones like
  plaster by torchlight, and next to nothing once that was turned down. A ball of water shows all that is behind it upside down and small. Of a lamp there it gathers the light into one point: over the whole of its disc it is four times as bright as white paper before that lamp with the lamp straight
  behind it, half as bright as the paper with the lamp some 40 degrees aside, a tenth at 57, and nothing with the lamp on the side of whoever looks. `SomaThroughDrop` (`SomaLiquidRipples.ush`) gives for each point of the picture the way one looks on through the drop, by how its skin faces there and
  how round it is (`Round`, by how fast that facing turns for each cm of skin: a sheet is no lens and shows none), and `SomaLiquidLamps` adds each lamp the more, the nearer it lies to that way. How near is near enough (`Spread`) grows with how fast that way changes from one point of the picture to the
  next, and all ways together make 1 however wide it is: a drop smaller than a point of the picture is as bright as it is on the whole. It is less by what the liquid takes and scatters on its way through, and by what it shows of its own colour: honey glints amber, a drop of oil or milk a quarter as much as one of water, glue hardly, and metal has
  a material of its own without it. A lamp that lies behind whatever is seen behind the drop is left out; no shadows are asked for beyond that, and for that `SomaDropLets` is 0.6 and not the 0.9 that both skins let through. What a look has of a colour of its own in the air (`ShowsInAir`, `ShowsThin`) is still what
  is seen of a splash before a dark wall with no lamp behind it: with next to none of it the splash was gone in a dark hall, so what is thin and round of water, a drop or a thread, has 0.15. The coat on a body, a film and a pool have none of this.
  Two things in it are what makes a few large drops read as water and not as chips (2026-12-26). A lamp is seen in a drop as sharply as the picture has points for: `Spread` is a tenth of how far the ways of two neighbouring points are apart, squared, and 0.004 at the least (it was a quarter and 0.03, by which a candle was a blur over half of any drop beside
  it). Only in a drop that is no more than a few points wide itself is it further, by 0.4 of the square of that: a single white point is taken for noise where the picture is smoothed over several frames, and no screen shows it as bright as it is. (Worked out for a lamp near by, as a screen shows it: a drop 3 points wide is 0.72 of
  white all over on the average, 0.50 without that and 0.76 as it was; one 12 points wide 0.25, 0.20 and 0.52, and that last is what was a chip.) And its own colour in the air shows at the rim of what is clear and hardly in its middle: 0.45 + 3.3 F^2 of it, with F one less the cosine that the skin is seen at. That is as much on a whole drop as if it lay all over it evenly, as it did, and the cloudier a liquid is the less it goes by it.
- **What has a body of clear liquid shows next to nothing of its own** (`SomaLiquidsClearLook`; since 2026-12-27). The engine lights the colour that its water has of its own by every lamp near by, and asks for no shadow of any of them without virtual shadow maps (`GetForwardDirectLightingSplit`), and by the light of the whole
  sky with nothing in its way (`UseBasePassSkylight`), with Lumen too. The stones of a dark hall beside it get next to nothing of all that. So the 6 % of a pale colour that water had there, and at the rim of a lump up to 20, came out as bright as paper: each lump larger than a thumb was a flat pale flake, water that had run
  together on an arm a white patch, a puddle a sheet of paper, and beside a candle what water scattered in a cm (3 % of the light) filled a lump with cream as well (`Comes`, above). Now `Water` and `Iridescent` have 0.015 of `Shows` and `ShowsInAir`, and a tenth of the `Scatters`, which is still far more than real water has. The
  small drops that a splash is seen by in the dark keep what they had (`ShowsThin`). That counts only as far as a thing is round (`Round`, as for the lamps in a drop): what is thin and flat is a pane. A puddle on stones that lie a few cm lower than what holds the liquid up is a case of it, for by how far it is to what is seen
  behind it, it hangs in the air (`On`). A look of a game's own that starts from what a look comes with, and not from a preset, still has the old numbers.
- **Nor does a pool of water where it is stirred** (`PoolCoversBroken` 0.05 for `Water`, 0.3 before; since 2026-12-27). Where a pool's surface stands higher than it lies at rest, or rises, a part of `PoolBrokenColour` lies on it, the colour of broken water: all of that part from a swell of 4 cm on. That is lit in the same way, by every
  lamp and the whole sky with no shadow, so whoever dived into a dark pool had pale blue boards with soft edges round them for a second, wider than they are tall. And each drop before one of those was a black hole, for behind a drop the engine leaves the pool's surface out, and with it the board. With a sixth of it a swell is still just told from the dark round it, and the drops are light before all of the pool. `Iridescent` keeps its 0.3: what lies on that where it is stirred are bands of its colours, which are seen by nothing else. A pool less than 20 cm deep has a number of its own as before (`PoolCoversBrokenShallow`): on a floor that is barely covered, the rings are seen by it.
- **What has been struck up out of a pool is seen before that pool, and is given its water behind it** (`SetSeenBefore`; `PoolAt`, `PoolAlong` and `PoolAcross` of the materials; since 2026-12-26). The engine draws its water without any other water behind it. So one saw the stone on the pool's bottom through each sheet of clear water, lit and dry, and before the dark pool
  that was a flat grey board, and each large drop a chip of it. Whoever strikes the drops out says which pool that is: the middle of its surface as that lies still, and a box as long and wide as it. Each point of the picture works out how much of the way on from there to what is seen behind goes under that surface, straight on, as the engine reckons how deep its water is; and as
  much of the pool's own water is in the way of the light as there would be (`PoolTakes` and `PoolScatters` by `PoolSeenInto`, of the drop's own look). The mist behind the drop ends at the surface. What the surface itself throws back, its waves and what it glows with aren't in it, nor a cover of its own colour (`PoolCovers`: clear liquids have none, and the drops of others are
  hardly seen through), and of two pools behind one drop only the one that was told last. A mesh that wears a clear liquid has nothing of this. With this, the rim and the sharper lamps the pass that draws the water takes 117 ms in place of 107, in the same frames and on the same processor as above ("How fast each corner goes").
