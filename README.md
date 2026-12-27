# Soma Liquid

Liquid for a game in Unreal, as a plugin: honey, water, oil, glue, or one of your own, that is poured, runs over things and people, clings, hangs in strands and is thrown. It is one simulation of the liquid itself, worked out on the graphics
chip, with pools beside it that stand, ripple and are waded in. Unreal 5.8 and 5.9. It needs nothing but the engine.

**Experimental**: the guide says what has been run, and where.

- **Put it in:** this folder as `Plugins/SomaLiquid` of a project with C++, and `SomaLiquid` named in the `.uproject`.
- **Use it:** [AGENTS.md](AGENTS.md) is the guide, for a person or a coding agent: the first liquid in three lines, every part, what it costs, what has been run and what has not, and the known gaps.
- **Change it:** [LIQUID.md](LIQUID.md) says how it works, what makes it fast and what was tried and thrown out. `python3 Tools/try.py` builds it in an empty project and runs its tests, in a few minutes: against what is known of real liquids, and (`chip`) the graphics chip against the processor.
