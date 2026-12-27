# Soma Liquid

Liquid for a game in Unreal, as a plugin: honey, water, oil, glue, or one of your own, that is poured, runs over things and people, clings, hangs in strands and is thrown. It is one simulation of the liquid itself, worked out on the graphics
chip, with pools beside it that stand, ripple and are waded in. Unreal 5.8 and 5.9. It needs nothing but the engine.

**Experimental**: the guide says what has been run, and where.

<p align="center"><img src="../../raw/films/kinds.webp" width="100%" alt="Five liquids, each poured on a ball of its own: water, quicksilver, oil, honey and melted cheese"></p>

**Thin and thick** (`kinds`): water, quicksilver, oil, honey and melted cheese, as much of each. It is one simulation, and what sets them apart is their numbers.

<table>
<tr>
<td width="50%"><img src="../../raw/films/honey.webp" width="100%" alt="Honey is poured on a round slab: the strand coils up where it comes down, and the heap spreads"></td>
<td width="50%"><img src="../../raw/films/splash.webp" width="100%" alt="Two balls fall into a pool of white water and strike drops out of it"></td>
</tr>
<tr>
<td><b>A pour</b> (<code>honey</code>): the strand coils up where it comes down, and the heap sinks into itself and spreads.</td>
<td><b>A splash</b> (<code>splash</code>): what is struck out of a pool is real drops, which fall back in. This is white water with a sheen of colours.</td>
</tr>
<tr>
<td><img src="../../raw/films/ice.webp" width="100%" alt="Cold goes across a pool and the stream that falls into it: both freeze as they stand, break up and thaw"></td>
<td><img src="../../raw/films/melt.webp" width="100%" alt="An orange ball on a pedestal melts from the top and runs over the edges"></td>
</tr>
<tr>
<td><b>Freezing</b> (<code>ice</code>): cold goes across a pool and the stream that falls into it. Both set as they stand, break up and thaw.</td>
<td><b>Melting</b> (<code>melt</code>): any mesh of a level can turn to liquid, all at once or from one place on, and the liquid looks as the mesh did.</td>
</tr>
<tr>
<td><img src="../../raw/films/upright.webp" width="100%" alt="A pool stands upright in a frame, and two balls fly through it"></td>
<td><b>Upright</b> (<code>upright</code>): a pool that stands on its side in a frame, with a gravity of its own; here it is quicksilver. What flies through it leaves rings and throws up drops.</td>
</tr>
</table>

Each of these is a scene of a few lines in [SomaLiquidLab.cpp](Source/SomaLiquidLab/Private/SomaLiquidLab.cpp), a bare room that comes with the plugin. To film them all again: `python3 Tools/try.py build film`; one of them, by its name, and with another liquid if you like: `python3 Tools/try.py film --scene upright --liquid pearl`.
These were drawn without a graphics chip, in plain light, where what shines mirrors a sky and nothing of the room. [AGENTS.md](AGENTS.md) says how to look at one live.

- **Put it in:** this folder as `Plugins/SomaLiquid` of a project with C++, and `SomaLiquid` named in the `.uproject`.
- **Use it:** [AGENTS.md](AGENTS.md) is the guide, for a person or a coding agent: the first liquid in three lines, every part, what it costs, what has been run and what has not, and the known gaps.
- **Change it:** [LIQUID.md](LIQUID.md) says how it works, what makes it fast and what was tried and thrown out. `python3 Tools/try.py` builds it in an empty project and runs its tests, in a few minutes: against what is known of real liquids, and (`chip`) the graphics chip against the processor.
