<p align="center"><img src="../../raw/films/title.webp" width="100%" alt="The word soma-liquid in letters of honey falls into a pool, splashes, floats and melts"></p>

# Soma Liquid

Soma Liquid is an experimental C++ plugin for Unreal Engine 5.8 and 5.9 that simulates liquids in real time, from water to honey and melted cheese. The plugin targets liquid volumes of a few litres that interact with gameplay, for example honey poured over a running character, a thrown ball of water that pushes a box, or oil spilled on a floor.

A particle solver computes the flow in GPU compute shaders, including viscosity, surface tension and optional elasticity. The particles collide with level geometry, physics bodies and animated skeletal meshes. Further compute shaders convert the particles to a triangle mesh, which Unreal renders with the materials of the plugin.

| Property | Value |
|---|---|
| Status | Version 0.1, experimental. The public API changes between commits. |
| Solver | Incompressible Lagrangian particle method with implicit pressure and viscosity solves |
| Hardware requirement | GPU with shader model 6. Without shader model 6, a CPU solver runs the simulation at about one ninth of the speed. |
| Resolution | Particle spacing of 6 mm by default, adjustable from 0.5 mm to 6 cm |
| Particle limit | 24,000 by default (5.2 litres at 6 mm), adjustable up to 200,000 |
| Frame rate | 61 frames per second with 36,000 particles at 1600 × 900 on an Apple M2 Max, see [Performance](#performance) |
| Tested | Unreal Engine 5.8.4 and 5.9.0 on macOS (Metal, M2 Max) and on Linux (Vulkan, software rendering with Mesa lavapipe). Most tests used 5.8.4. |
| Not tested | Windows, Direct3D 12, consoles, any GPU other than the M2 Max, network games, split screen |
| Dependencies | None outside the engine. No engine modifications. |
| Licence | [MIT License](LICENSE) |

The plugin is unsuitable for oceans, rivers and flooded rooms, because memory and frame time increase with the particle count. The Water plugin of Unreal Engine covers oceans, rivers and lakes. The simulation runs locally on each machine, and the plugin replicates no state over the network.

## Example scenes

The clips on this page are recordings of the scenes in the module `SomaLiquidLab`, simulated with a fixed time step of 1/60 s and played at real speed. A CPU rendered the clips with a software Vulkan driver, so the clips are no indication of the frame rate.

`title`, at the top of the page: a single simulation with 170,000 particles computes the pool and the letters. A force field along the strokes of each letter (`FSomaFluidPull`) attracts the liquid of that letter and, in the pool, compensates 90 to 97% of the weight, so that the letter floats. The force field follows the centre of mass of the liquid. Gravity and the pressure of the pool therefore determine the vertical motion of a letter, apart from a linear drag of 5 s⁻¹ in the pool. Horizontal motion and rotation are disabled. The force field of a letter decreases to zero between 3.2 and 5.2 s after the start of the fall, and the liquid flows into the pool. A drain at the bottom of the pool then removes the added volume. In the second half of the melting, the viscosity of the pool increases from 3 to 60 cm²/s, which damps the waves before the scene repeats. A cross-fade of 0.2 s connects the end of the clip to the beginning. Particle spacing: 17 mm. Solver rate: 120 steps per second.

<p align="center"><img src="../../raw/films/kinds.webp" width="100%" alt="Water, mercury, oil, honey and melted cheese poured onto five spheres"></p>

`kinds`: five liquids poured onto spheres with a diameter of 5 cm, each at 5 cm³/s. From left to right: water, mercury, oil, honey and melted cheese, with kinematic viscosities of 0.01, 0.015, 2.5, 200 and 100 cm²/s. The cheese is viscoelastic. Particle spacing: 1.5 mm.

<table>
<tr>
<td width="50%"><img src="../../raw/films/honey.webp" width="100%" alt="Honey poured onto a disc: the strand coils and the heap spreads"></td>
<td width="50%"><img src="../../raw/films/splash.webp" width="100%" alt="Two spheres hit a pool of white liquid and eject drops"></td>
</tr>
<tr>
<td><code>honey</code>: honey (200 cm²/s) falls 9.5 cm onto a disc with a diameter of 11 cm, at 8 cm³/s. The solver contains no dedicated model for strands or coiling. Particle spacing: 1.5 mm.</td>
<td><code>splash</code>: spheres with diameters of 32 and 26 cm hit a pool of 130 × 180 cm. The pool surface is a height field with 5 cm cells. The spray consists of particles with a spacing of 1 cm, at most 20,000 new particles per second. Liquid: preset <code>Pearl</code> (0.01 cm²/s).</td>
</tr>
<tr>
<td><img src="../../raw/films/ice.webp" width="100%" alt="A pool and a stream of water freeze, break up and thaw"></td>
<td><img src="../../raw/films/melt.webp" width="100%" alt="An orange mesh on a pedestal melts from the top and flows over the edges"></td>
</tr>
<tr>
<td><code>ice</code>: a cold zone moves across a pool of 150 × 220 cm and a stream of 1.5 litres per second, both water. Frozen regions remain solid for 1.6 s and then thaw within 1.6 s. Particle spacing of the stream: 6 mm.</td>
<td><code>melt</code>: 26,245 particles replace a static mesh with a width of 36 cm. Melting starts at the top and spreads at 14 cm/s. Six captures of the original mesh provide the colours of the liquid surface. Liquid: preset <code>Cheese</code> with a viscosity of 300 cm²/s. Particle spacing: 9 mm.</td>
</tr>
<tr>
<td><img src="../../raw/films/upright.webp" width="100%" alt="Two spheres fly through a vertical pool of mercury in a frame"></td>
<td><code>upright</code>: two spheres, launched at 6.4 and 4.8 m/s, pass through a vertical pool of 150 × 130 cm. The pool surface is a height field with 1.5 cm cells and a restoring force perpendicular to the plane of the pool. The ejected drops are particles. Liquid: preset <code>Quicksilver</code> (mercury).</td>
</tr>
</table>

[SomaLiquidLab.cpp](Source/SomaLiquidLab/Private/SomaLiquidLab.cpp) contains the code of the scenes. To run a scene interactively in a project with the plugin:

```sh
UnrealEditor <project> "/Engine/Maps/Entry?game=/Script/SomaLiquidLab.SomaLiquidLab" -game -LiquidLab=honey
```

## Installation

1. Copy the repository to `Plugins/SomaLiquid` in the project folder. The plugin contains C++ code, so a Blueprint-only project requires one empty C++ class.
2. Enable the plugin in the `.uproject` file: `{ "Name": "SomaLiquid", "Enabled": true }`.
3. Add `"SomaLiquid"` to the module dependencies in the `Build.cs` file of each module that includes a header of the plugin.
4. For packaged builds on Windows and Linux, enable shader model 6 in `Config/DefaultEngine.ini`. Projects created from the templates of Epic Games already contain the setting.

```ini
[/Script/WindowsTargetPlatform.WindowsTargetSettings]
+D3D12TargetedShaderFormats=PCD3D_SM6

[/Script/LinuxTargetPlatform.LinuxTargetSettings]
+TargetedRHIs=SF_VULKAN_SM6
```

## Usage

In the editor, add the component *Soma Liquid Spout* to an actor, select a liquid under *Preset*, and start *Play In Editor*. The stream leaves the component along the X axis.

In C++, inside a member function of an actor:

```cpp
#include "SomaFluidComponent.h"
#include "SomaLiquids.h"
#include "SomaSpoutComponent.h"

// A stream of honey with 40 cm3/s at 50 cm/s, from 200 cm above the actor.
const FVector Base = GetActorLocation();
USomaSpoutComponent::StandOf(this, Base + FVector(0.0, 0.0, 200.0), Base, 40.f, 50.f,
	USomaLiquids::Preset(ESomaLiquidPreset::Honey));

// 300 cm3 of water, released with zero velocity 150 cm above a point next to the actor.
USomaFluidComponent* Fluid = USomaFluidComponent::Of(GetWorld());
const int32 Water = Fluid->AddLiquidOf(USomaLiquids::Preset(ESomaLiquidPreset::Water));
Fluid->Pour(Water, Base + FVector(100.0, 0.0, 150.0), FVector::ZeroVector, 300.f);
```

## Components

All classes are available in C++ and Blueprint. [AGENTS.md](AGENTS.md) documents the complete API.

| Class | Function |
|---|---|
| `USomaFluidComponent` | Particle simulation. `USomaFluidComponent::Of(World)` returns the shared instance of a world. `Pour` and `Throw` add liquid, `AddDrain` removes liquid. |
| `USomaSpoutComponent` | Emits a stream with a specified flow rate, speed and width. |
| `USomaLiquidComponent` | Pool with a wave simulation. |
| `USomaSplashComponent` | Emits particles where a body enters or leaves a pool. |
| `USomaUprightPoolComponent` | Vertical pool in a doorway or frame, without collision. Characters can pass through the surface. |
| `USomaLiquidColumnComponent` | Narrow column of liquid along any path, with gravity toward the path. `FallDown` ends that gravity: the column falls and breaks up into drops (experimental). |
| `USomaLiquidPillarComponent` | Wide upright column of liquid with gravity toward its axis, with bubbles and lamps, large enough for a body. `Collapse` ends that gravity: the column falls and spreads over the floor (experimental). |
| `USomaMeltComponent` | Replaces a mesh with particles of the same shape and colour. |
| `USomaColds` | Freezes particles and pools within a cone or sphere for a specified time. |
| `USomaPoolIceComponent` | Collision for the frozen part of a pool. |
| `USomaBlobComponent` | Ball of liquid that retains its shape, similar to a water balloon, and bursts under load. |
| `USomaFluidBudgetComponent` | Limits the amount of particle liquid in a level. |
| `USomaLiquidAsset` | Data asset with the physical and visual properties of a liquid. |

## Settings

| Property | Default | Meaning |
|---|---|---|
| `USomaFluidComponent::ParticleSize` | 0.6 cm | Particle spacing. Halving the spacing requires eight times as many particles for the same volume. |
| `USomaFluidComponent::MostParticles` | 24,000 | Maximum number of simulated particles |
| `USomaFluidComponent::MostSteps` | 4 | Maximum number of substeps per frame |
| `USomaFluidComponent::SkinCell` | 1.0 | Cell size of the surface grid, relative to the particle spacing |
| `USomaSpoutComponent::Flow` | 150 cm³/s | Flow rate |
| `USomaSpoutComponent::Speed` | 50 cm/s | Exit speed |
| `USomaSpoutComponent::Width` | 0 cm | Width of a flat stream. A value of 0 produces a round stream. |
| `FSomaLiquidBehaviour::Viscosity` | 0.01 cm²/s | Kinematic viscosity |
| `FSomaLiquidBehaviour::Coheres` | 0.16 | Surface tension divided by density, in units of 109 cm³/s² |
| `FSomaLiquidBehaviour::Density` | 1 g/cm³ | Density, used for the impulses on physics bodies |
| `FSomaLiquidBehaviour::Springs` | 0 cm²/s² | Elastic modulus divided by density. A value of 0 disables elasticity. |
| `FSomaLiquidBehaviour::Remembers` | 1 s | Relaxation time of the elastic stress |
| `FSomaLiquidBehaviour::Stretches` | 0 | Maximum extension ratio of an elastic liquid. A value of 0 disables the limit. |
| `FSomaLiquidLook::CoatThick` | 0 cm | Mean thickness of the coat on a wetted skeletal mesh (experimental). A value of 0 produces a film without thickness. The preset `Glue` uses 1.3 cm. |
| `USomaLiquidComponent::Sheen` (field `Covers`) | 0 | Maximum opacity, from 0 to 1, of coloured patches on a thin film on a floor (experimental). The patches make a transparent film visible in a dark room. A value of 0 disables the patches. |
| Console variable `soma.FluidGpu` | 1 | A value of 0 selects the CPU solver. |

The plugin includes eleven liquid presets:

| Preset | Kinematic viscosity (cm²/s) | Elastic |
|---|---|---|
| `Water`, `Iridescent`, `Pearl` | 0.01 | no |
| `Quicksilver` (mercury) | 0.015 | no |
| `Oil` | 2.5 | no |
| `Slime` | 30 | no |
| `Syrup` | 50 | no |
| `Alabaster` | 60 | yes |
| `Glue` | 67 | no |
| `Cheese` | 100 | yes |
| `Honey` | 200 | no |

## Architecture

### Frame pipeline

1. Emission (CPU): spouts, `Pour`, `Throw`, splashes and melting meshes add particles to a `USomaFluidComponent`.
2. Collider collection (CPU): the component collects the colliders near the liquid and computes the velocity of each collider.
3. Simulation (GPU): the component uploads particles and colliders. Compute shaders advance the particles in one or more substeps.
4. Surface extraction (GPU): compute shaders sample the particles into a sparse grid with blocks of 8 × 8 × 8 cells and extract a triangle mesh with the surface nets method.
5. Rendering (GPU): a scene proxy draws the mesh in the same frame with an indirect draw call. Transparent liquids use the shading model Single Layer Water, metallic liquids use Default Lit.
6. Wet surfaces (GPU): a compute pass writes thin liquid films into a texture in the UV layout of the wetted skeletal mesh. An overlay material renders the films. For a liquid with a `CoatThick` above 0 (experimental), a second compute pass simulates the flow of the coat along the surface, and the overlay material displaces the vertices by the thickness of the coat. Vertices at the same position are displaced in a common direction, so the coat has no gaps along hard edges of the mesh. On parts of the mesh with a two-sided material, such as cloth, the coat covers both sides and is displaced toward the camera.
7. Readback: the CPU receives positions, velocities and contacts. Gameplay queries and events are based on the readback and lag the rendered liquid by one frame.

Pools use a separate CPU simulation: a height field with a two-dimensional wave equation. By default, the wave speed is that of real water waves with a length of 60 cm, for example 97 cm/s at a depth of 60 cm. A particle that falls into a pool is deleted and creates a wave.

### Solver

The solver is a mesh-free Lagrangian method for incompressible free-surface flow. Each particle represents a constant volume, equal to the cube of the particle spacing. The interaction radius is 1.67 particle spacings. A substep consists of six operations:

1. Neighbour search with a hash grid, at most 40 neighbours per particle.
2. Gravity and surface tension forces.
3. First pressure solve with conjugate gradients, by default at most 60 iterations.
4. Implicit solve for viscosity and elastic stress with conjugate gradients, at most 40 iterations. The matrix includes the change of the surface tension over the substep, following Hysing (2006), so that surface tension does not limit the length of the substep.
5. Second pressure solve, which removes the divergence introduced by the viscosity solve.
6. Particle motion with collision tests along the path of each particle.

The pressure discretisation between pairs of particles is based on [He et al. (2020)](https://arxiv.org/abs/2001.09421). The pressure can become negative, and negative pressure provides the cohesion of strands and jets. Each substep corrects 20% of the volume error. Elastic liquids use the FENE-P constitutive model and one empirical term that closes gaps between particles in stretched strands.

The solver limits the length of a substep so that a particle moves at most four particle spacings. Isolated particles are exempt, and up to 0.5% of all particles may move up to 24 particle spacings (`MayBeQuick`, experimental), because a few fast drops would otherwise double the number of substeps for the whole liquid. If a frame requires more than `MostSteps` substeps, the simulation advances by less than the frame time and the liquid moves in slow motion.

The solver corrects particle positions at the end of a substep, separately from the velocities. In deep liquid it reduces the velocity of a particle by the displacement that the corrections have reversed, and it limits the displacement of a particle relative to its neighbours to one interaction radius per substep. Without these two steps, a water tank with a depth of 10 cm (particle spacing: 6.3 mm) does not come to rest at one substep per frame and 60 frames per second.

The compute shaders and the CPU solver implement the same algorithm. The CPU solver also runs in processes without rendering, such as dedicated servers.

The solver excludes liquid at rest from the simulation, and the liquid remains visible. The simulation of the liquid resumes when a character, a moving object or other liquid approaches.

### Collision

| Collider | Representation in the solver |
|---|---|
| Components that block the channel `PhysicsBody` | Simple collision shapes: spheres, boxes, capsules and convex hulls. Triangles for components with *Use Complex Collision As Simple*. |
| Landscapes | Height data around the liquid |
| Skeletal meshes of pawns, and skeletal meshes with the component tag `SomaLiquidLiesOn` | Points on the animated surface with normal and velocity. The CPU skins the most detailed level of detail with at most 9,000 vertices. |
| `UProceduralMeshComponent` with the component tag `SomaLiquidLiesOn` | Vertices and triangles of the current frame, for example of a simulated cloth |

The solver applies a no-slip condition at contacts, and particles in contact with a moving collider follow the motion of the contact point. As a result, honey remains on a moving arm and water runs off.

The component computes the momentum that the liquid transfers to each collider and applies the momentum as an impulse to physics bodies. The event `OnPushed` reports forces above 5 N, including forces on animated characters, which receive no impulse.

## Performance

Frame rates of a complete scene with level, character and liquid:

| Particles (average) | Volume | Frames per second |
|---|---|---|
| 19,000 | 1.2 l | 77 |
| 36,000 | 2.3 l | 61 |
| 60,000 | 3.8 l | 44 |
| 82,000 | 5.3 l | 35 |

The measurements were made on 24 December 2026 on an Apple M2 Max with 30 GPU cores (macOS, Metal, Unreal Engine 5.8, 1600 × 900). The scene is the level of Epic's Game Animation Sample with a running character under twelve streams of four liquids. Settings: particle spacing 4 mm, `MostSteps` 3, scalability level 2 for global illumination, reflections, shadows and post processing, `r.AntiAliasingMethod 2`.

The first and the last row of the table correspond to a cost of about 0.25 ms per frame for each additional 1,000 particles. On the same machine, a substep with 123,000 particles required 18 ms with the compute shaders and 167 ms with the CPU solver.

The solver buffers occupied up to 44 MB of GPU memory with 15,000 particles. The texture for wet surfaces occupies about 40 MB per character. A coat with a thickness (`CoatThick`) requires another 25 to 40 MB per body, depending on the reference pose: arms that are stretched out to the sides enlarge the volume texture.

## Limitations

- Strands with a diameter below about two particle spacings break into drops. Films thinner than about one third of the spacing become part of the wet-surface texture and stop flowing.
- Pools have no volume. Currents, overflow, a changing water level and buoyancy are not simulated.
- The preset `Water` has one quarter of the surface tension of real water, and small ripples decay faster than in reality.
- Particle liquid with a low viscosity may not come to rest if g · depth · (substep length)² / (particle spacing)² exceeds about 25. With a particle spacing of 6 mm and one substep per frame, this value corresponds to a depth of about 33 cm at 60 frames per second and 15 cm at 40 frames per second. The simulation then continues at full cost. A shorter substep (`soma.FluidStepRate 120`) or a pool (`USomaLiquidComponent`) avoids the problem.
- On parts of a mesh with a one-sided material, a coat with a thickness (`CoatThick`) is displaced along the vertex normals. If a cloth simulation deforms such a part, the normals and tangents of the mesh have to be updated in every frame. With outdated normals, the coat can lie behind the cloth and be invisible.
- Different liquids do not mix, and no material absorbs liquid.
- The liquid surface casts no shadow.
- Wet surfaces of skeletal meshes are missing in hardware ray-traced reflections. Level geometry and props have no wet-surface texture.
- `USomaFluidComponent` reports slippery and sticky contacts to gameplay code but does not change the movement of characters.

## Tests

`python3 Tools/try.py` creates an empty project, builds the plugin and runs five test commandlets with the CPU solver, without rendering. The environment variable `UE_ROOT` specifies the engine folder.

| Unreal Engine | Platform | Passed checks |
|---|---|---|
| 5.8.4 | Linux | 332 of 332 |
| 5.9.0 | Linux | 332 of 332 |

The commandlet `SomaFluidTextbook` compares the solver with analytical solutions and published formulas. Results of 25 December 2026 with Unreal Engine 5.8.4:

| Test case | Simulation | Reference |
|---|---|---|
| Honey film with a thickness of 6 mm on a vertical wall: flow speed | 0.559 cm/s | 0.588 cm/s, analytical solution |
| Elongated drop that relaxes to a sphere: surface tension divided by density | 63.8 cm³/s² | 60 cm³/s², input value |
| Liquid sphere with a diameter of 5 cm and a viscosity of 10 cm²/s, impact on a wall at 250 cm/s: spread diameter | 11.55 cm | 11.24 cm, [Roisman (2009)](https://doi.org/10.1063/1.3129283) |
| Same impact with a viscosity of 100 cm²/s: spread diameter | 7.47 cm | 7.14 cm, Roisman (2009) |
| Falling honey stream with 3 cm³/s: diameter 3 cm below the outlet | 0.40 cm | 0.37 cm, one-dimensional theory of a viscous thread |

`python3 Tools/try.py chip` compares the compute shaders with the CPU solver. The average difference in particle position was at most 0.00007 cm over 152 substeps on the M2 Max.

`python3 Tools/try.py film` renders the example clips. The options `--scene upright --liquid pearl` render a single scene with a different liquid. The command requires a GPU with shader model 6, and either `img2webp` or the Python package Pillow.

## Documentation

- [AGENTS.md](AGENTS.md): API reference with examples, measured costs, test status and known gaps
- [LIQUID.md](LIQUID.md): solver design, GPU implementation, optimisation measurements and rejected approaches
