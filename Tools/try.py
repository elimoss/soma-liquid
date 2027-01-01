#!/usr/bin/env python3
"""Builds and tries this plugin by itself: in an empty project that has nothing in it but the plugin and one file that includes every header a game can use.

    python3 Tools/try.py [build] [game] [looks] [run] [chip] [film] [--scene NAME] [--liquid NAME] [--in PROJECT] [--set NAME=VALUE] [--kind Shipping] [--at FOLDER] [--log FILE] [--unreal FOLDER] [--editor PROGRAM] [--without PLUGIN,PLUGIN] [--at-once N] [--switch SWITCH] [-- MORE FOR THE BUILD]

build   the editor with the plugin (unless something else is asked for: this, and then run)
game    compiled as a finished game has it, without the editor and not linked (Development, or the --kind that is asked for)
looks   writes the materials in Content/Liquid again (the commandlet SomaLiquidLooks), here as well as in the project: after a change to how a liquid looks
run     the plugin's own tests in it, without a renderer: what is wrong, and how many of their checks are right. The commandlets SomaFluidTextbook (the solver by itself, against what
        is known of liquids), SomaLiquidTry (each thing that a game can do with liquid), SomaRestsTest (what lies at rest), SomaBlobTest (a
        blob in a skin) and SomaMeltTest (something solid that melts, and what bears on liquid that has set)
chip    SomaLiquidTry once more with the liquid on the graphics chip, where every few frames one step is taken on the processor too: how far the two come out apart. It needs a
        chip that Unreal draws on with shader model 6. The first time in a project Unreal compiles its own shaders for it, which can take many minutes
film    the moving pictures of README.md: each scene of the plugin's own lab (the module SomaLiquidLab, whose SomaLiquidLab.cpp says what is in them), or those that --scene names, into Saved/Films of this
        folder or where --films says. It needs what chip does, and img2webp (of Google's webp tools: brew install webp, apt install webp) or Python's Pillow; without either the single pictures stay

The project is made in Saved/Try of this folder, or where --at says, with a copy of the plugin in it; what has been compiled there stays for the next time, about 3 GB. Unreal: --unreal, or
UE_ROOT, or where Epic's launcher puts it. --without: plugins of Epic's own that this Unreal has nothing to compile a game with.
--in: a project that has the plugin and has been built, whose editor runs them (run, chip and film) in place of the empty one. --set: a console variable for the tests (it can be said several times).
--switch: one more for the editor as it runs (it can be said several times), such as --switch=-ddc=NoZenLocalFallback on a machine where Epic's own data server can't start.
--liquid: the scenes with this liquid in place of their own (water, pearl, oil, syrup, honey, glue, iridescent, slime, cheese, alabaster, quicksilver); kinds has five and keeps them.
--size: how large a film's pictures are drawn, if not as README.md has them; it is half as wide and high, four points to one. --quality: how well its pictures are kept, of 100.
--editor: what starts the editor in place of that Unreal's own UnrealEditor-Cmd, such as a script that sets something for it first.
--at-once: how many of the tests run side by side (1: one after another). Each is an editor of its own, some 2 GB; with all of them at once they take as long as the longest.
"""
import argparse, filecmp, os, re, shutil, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
FOR = {'darwin': 'Mac', 'win32': 'Win64'}.get(sys.platform, 'Linux')
USUAL = {'Mac': '/Users/Shared/Epic Games/UE_5.8', 'Win64': r'C:\Program Files\Epic Games\UE_5.8', 'Linux': '/opt/unreal/UE_5.8'}[FOR]
PARTS = ('Config', 'Content', 'Shaders', 'Source')
# The scenes, and how large each is drawn: README.md shows two of them at the page's whole width (title and kinds), and the others at half of it.
SCENES = {'honey': '1280x704', 'kinds': '1600x896', 'splash': '1280x704', 'ice': '1280x704', 'melt': '1280x704', 'upright': '1280x704', 'title': '2016x616', 'column': '1600x880', 'falls': '1600x880', 'tube': '1600x880', 'coat': '1024x1280'}


def put(path, text):
	"""(a file that says the same already is left as it is, so that only what has changed is compiled)"""
	path.parent.mkdir(parents=True, exist_ok=True)
	if not path.exists() or path.read_text() != text:
		path.write_text(text)


def copy(to):
	"""The plugin as it is here, into the project: what is new or has changed, and without what is gone."""
	want = {Path('SomaLiquid.uplugin')}
	for part in PARTS:
		want |= {f.relative_to(HERE) for f in (HERE / part).rglob('*') if f.is_file()}
	for one in want:
		if not (to / one).exists() or not filecmp.cmp(HERE / one, to / one, shallow=False):
			(to / one).parent.mkdir(parents=True, exist_ok=True)
			shutil.copyfile(HERE / one, to / one)
	for part in PARTS:
		for f in list((to / part).rglob('*')):
			if f.is_file() and f.relative_to(to) not in want:
				f.unlink()


def project(at, without):
	copy(at / 'Plugins' / 'SomaLiquid')
	put(at / 'LiquidTry.uproject', '''{
	"FileVersion": 3,
	"EngineAssociation": "",
	"Modules": [ { "Name": "LiquidTry", "Type": "Runtime", "LoadingPhase": "Default" } ],
	"Plugins": [ { "Name": "SomaLiquid", "Enabled": true }WITHOUT ]
}
'''.replace('WITHOUT', ''.join(f', {{ "Name": "{name}", "Enabled": false }}' for name in without)))
	# (what the liquid needs to go on the graphics chip: Unreal by itself takes shader model 5 in a project that says nothing of it)
	put(at / 'Config' / 'DefaultEngine.ini', '''[/Script/WindowsTargetPlatform.WindowsTargetSettings]
+D3D12TargetedShaderFormats=PCD3D_SM6

[/Script/LinuxTargetPlatform.LinuxTargetSettings]
+TargetedRHIs=SF_VULKAN_SM6
''')
	for name, kind in (('LiquidTry', 'Game'), ('LiquidTryEditor', 'Editor')):
		put(at / 'Source' / (name + '.Target.cs'), f'''using UnrealBuildTool;

public class {name}Target : TargetRules
{{
	public {name}Target(TargetInfo Target) : base(Target)
	{{
		Type = TargetType.{kind};
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("LiquidTry");{"" if kind == "Editor" else chr(10) + chr(9) * 2 + "bDisableLinking = true;"}
	}}
}}
''')
	put(at / 'Source' / 'LiquidTry' / 'LiquidTry.Build.cs', '''using UnrealBuildTool;

public class LiquidTry : ModuleRules
{
	public LiquidTry(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "SomaLiquid" });
	}
}
''')
	headers = sorted(f.name for f in (HERE / 'Source' / 'SomaLiquid' / 'Public').glob('*.h'))
	put(at / 'Source' / 'LiquidTry' / 'LiquidTry.cpp', '// Every header of the liquid that a game can use (Tools/try.py).\n' + ''.join(f'#include "{h}"\n' for h in headers) +
		'#include "Modules/ModuleManager.h"\n\nIMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, LiquidTry, "LiquidTry");\n')


def ran(command, log):
	"""Runs it with all it says in the log."""
	with open(log, 'w') as out:
		return subprocess.run([str(c) for c in command], stdout=out, stderr=subprocess.STDOUT).returncode


def tell(ended, log, wanted):
	"""Says what of all that a run said is wanted."""
	said, had = Path(log).read_text(errors='replace').splitlines(), set()
	for line in said:
		if re.search(wanted, line) and line not in had and len(had) < 60:
			had.add(line)
			print(line[:330])
	return ended, said


# What a run says when something of the liquid's went wrong, whatever it ends with.
BAD = r'WRONG: |Fatal error|Assertion failed|Ensure condition failed|Log(SomaLiquid\w*|Material|Shaders?|ShaderCompilers): Error'


def own(ended, said):
	"""Unreal ends with 1 as well when it has logged an error of its own (5.9 does in a project as empty as this one), so that is said, and not taken for wrong."""
	errors = sorted({re.sub(r'^.*?(Log\w+: )(Display: \1)?', r'\1', l.strip()) for l in said if re.search(r'Log\w+: Error: ', l)})
	return f' (Unreal ended with {ended}; errors it logged: {"; ".join(errors)[:300] or "none"})' if ended else ''


# What a comparison of the two solvers says (soma.FluidGpuCheck), and how far apart they may be on the whole (cm). (Where liquid strikes hard single particles end a centimetre apart,
# and so they do on the processor alone if each is set off by a millionth of one: that is rounding, and no fault.)
CHECK = re.compile(r'fluid check: one step of (\d+) particles, here and on the graphics chip: (\S+) cm apart on average and (\S+) at the most')
APART = 0.001


def compared(said):
	"""How many steps were compared, and whether they came out the same."""
	steps = [(int(m[1]), float(m[2]), float(m[3])) for m in map(CHECK.search, said) if m]
	why = sorted({l.split('no step on the graphics chip: ')[1] for l in said if 'no step on the graphics chip: ' in l})
	if not steps:
		print('   no step was compared: ' + ('; '.join(why) or 'the log does not say why')[:300])
		return False
	far = sorted((s[2] for s in steps), reverse=True)
	print(f'   {len(steps)} steps compared, of {min(s[0] for s in steps)} to {max(s[0] for s in steps)} particles: at most {max(s[1] for s in steps):.5f} cm apart on average (may be {APART}); '
		f'the furthest particle {far[0]:.4f} cm, and {far[len(far) // 2]:.5f} in the middle one of them')
	return all(s[1] <= APART for s in steps) and not why


def moving(shots, to, quality):
	"""One moving picture of them all, thirty to the second, that begins again by itself (an animated WebP)."""
	if shutil.which('img2webp'):
		return subprocess.run(['img2webp', '-loop', '0', '-min_size', '-lossy', '-q', str(quality), '-m', '6', '-d', '33', *map(str, shots), '-o', str(to)], stdout=subprocess.DEVNULL).returncode == 0
	try:
		from PIL import Image
	except ImportError:
		return False
	first, *rest = [Image.open(one) for one in shots]
	first.save(to, save_all=True, append_images=rest, duration=33, loop=0, quality=quality, method=6, minimize_size=True)
	return True


def main():
	ask = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ask.add_argument('what', nargs='*', help='build, game, looks, run, chip, film')
	ask.add_argument('--at', type=Path, default=HERE / 'Saved' / 'Try')
	ask.add_argument('--in', type=Path, dest='has', metavar='PROJECT')
	ask.add_argument('--set', action='append', default=[], dest='sets', metavar='NAME=VALUE')
	ask.add_argument('--editor', type=Path)
	ask.add_argument('--log', type=Path)
	ask.add_argument('--kind', default='Development')
	ask.add_argument('--without', default='')
	ask.add_argument('--at-once', type=int, default=1, metavar='N')
	ask.add_argument('--switch', action='append', default=[])
	ask.add_argument('--scene', action='append', choices=SCENES)
	ask.add_argument('--liquid', metavar='NAME')
	ask.add_argument('--films', type=Path, default=HERE / 'Saved' / 'Films', metavar='FOLDER')
	ask.add_argument('--size')
	ask.add_argument('--quality', type=int, default=82)
	ask.add_argument('--unreal', type=Path, default=Path(os.environ.get('UE_ROOT') or USUAL))
	mine, more = sys.argv[1:], []
	if '--' in mine:
		mine, more = mine[:mine.index('--')], mine[mine.index('--') + 1:]
	told = ask.parse_args(mine)
	has = told.has.resolve() if told.has else None
	what = told.what or (['run'] if has else ['build', 'run'])
	if has and set(what) - {'run', 'chip', 'film'}:
		ask.error('--in is for run, chip and film: that project is built its own way')
	at = has.parent if has else told.at.resolve()
	if not has:
		project(at, [name for name in told.without.split(',') if name])
	uproject = has or at / 'LiquidTry.uproject'
	log = (told.log or at / 'Saved' / ('Logs/liquid_try' if has else 'try')).resolve()
	log.parent.mkdir(parents=True, exist_ok=True)
	build = told.unreal / 'Engine' / 'Build' / 'BatchFiles' / ('Build.bat' if FOR == 'Win64' else f'{FOR}/Build.sh')
	wrong, built = 0, True
	for one, target, kind in (('build', 'LiquidTryEditor', 'Development'), ('game', 'LiquidTry', told.kind)):
		if one in what:
			ended, said = tell(ran([build, target, FOR, kind, f'-project={at / "LiquidTry.uproject"}', '-waitmutex', *more], f'{log}_{one}.log'), f'{log}_{one}.log', r' error[ :]|^Error|Error:|is only supported|Result:|Total execution')
			print(f'{one} ({target}, {kind}): exit {ended}, {sum(1 for l in said if re.match(r"\[\d+/\d+\] Compile", l))} files')
			wrong += ended != 0
			built = built and (ended == 0 or one != 'build')
	editor = told.editor or told.unreal / 'Engine' / 'Binaries' / {'Mac': 'Mac/UnrealEditor-Cmd', 'Win64': 'Win64/UnrealEditor-Cmd.exe', 'Linux': 'Linux/UnrealEditor-Cmd'}[FOR]
	# (The switch about reports: with -unattended it keeps Unreal from starting its crash reporter, a window on somebody's screen, for a warning too. What went wrong stands in the log.
	# Those about the trace: Epic's profiler has a thread of its own that writes into the log within the first second, just as Unreal takes down its count of memory. Now and then, on Linux, that ended the whole program there.)
	quiet = ['-unattended', '-nosplash', '-nosound', '-stdout', '-FullStdOutLogOutput', '-ini:EditorSettings:[/Script/UnrealEd.CrashReportsPrivacySettings]:bSendUnattendedBugReports=False',
		'-notraceserver', '-notracethreading', '-trace=none', *told.switch]
	if 'looks' in what and built:
		here, there = HERE / 'Content' / 'Liquid', at / 'Plugins' / 'SomaLiquid' / 'Content' / 'Liquid'
		had = {f.name for f in there.glob('M_SomaLiquid*.uasset')}
		for f in had:
			(there / f).unlink()
		ended, said = tell(ran([editor, uproject, '-run=SomaLiquidLooks', '-nullrhi', *quiet], f'{log}_looks.log'), f'{log}_looks.log', r'SomaLiquidLooks: |Fatal|Assertion|Ensure condition|LogMaterial: (Warning|Error)')
		made = {f.name for f in there.glob('M_SomaLiquid*.uasset')}
		fine = made >= had and bool(made) and not any(re.search(BAD, l) for l in said)
		print(f'looks: {"right" if fine else "wrong"}, {len(made)} materials written' + (f'; not written: {", ".join(sorted(had - made))}' if had - made else '') + own(ended, said))
		wrong += not fine
		for f in made if fine else ():
			shutil.copyfile(there / f, here / f)
	tests = [(test, False) for test in ('SomaFluidTextbook', 'SomaLiquidTry', 'SomaRestsTest', 'SomaBlobTest', 'SomaMeltTest') if 'run' in what] + [('SomaLiquidTry', True)] * ('chip' in what)
	where = lambda test, chip: f'{log}_{test}{"_chip" if chip else ""}.log'

	def begin(test, chip):
		sets = ['soma.FluidGpuCheck=17'] * chip + told.sets
		return ran([editor, uproject, f'-run={test}', *(['-AllowCommandletRendering', '-RenderOffscreen'] if chip else ['-nullrhi']), *([f'-Set={",".join(sets)}'] if sets else []), *quiet], where(test, chip))

	with ThreadPoolExecutor(max(1, told.at_once)) as pool:
		for test, chip, run in [(*one, pool.submit(begin, *one)) for one in tests if built]:
			ended, said = tell(run.result(), where(test, chip), r'WRONG: |: \d+ of \d+ right|Fatal|Assertion|Ensure condition|Message dialog closed|LogSomaLiquid\w*: (Warning|Error)|Unable to find (?!required SDK|shader format)|is not a')
			fine = any(re.search(r': (\d+) of \1 right', l) for l in said) and not any(re.search(BAD, l) for l in said)
			fine = (not chip or compared(said)) and fine
			print(f'{"chip" if chip else "run"} ({test}): {"right" if fine else "wrong"}, {sum("right: " in l for l in said)} checks right' + own(ended, said))
			wrong += not fine
	for scene in (told.scene or SCENES) if 'film' in what and built else ():
		name = scene + (f'_{told.liquid}' if told.liquid else '')
		shots, to, (wide, high) = log.parent / f'film_{name}', told.films.resolve() / f'{name}.webp', (told.size or SCENES[scene]).split('x')
		# (Unreal makes a shader when it is first asked for, and draws something plain in its place until then: with any that came during the film it is filmed again, and has them)
		for again in range(3):
			shutil.rmtree(shots, ignore_errors=True)
			shots.mkdir(parents=True)
			ended, said = tell(ran([editor, uproject, '/Engine/Maps/Entry?game=/Script/SomaLiquidLab.SomaLiquidLab', '-game', '-windowed', '-ForceRes', f'-ResX={wide}', f'-ResY={high}', '-RenderOffscreen',
				f'-LiquidLab={scene}', f'-LiquidLabFilm={shots}', *([f'-LiquidLabOf={told.liquid}'] if told.liquid else []), *([f'-Set={",".join(told.sets)}'] if told.sets else []), *quiet], f'{log}_film_{name}.log'), f'{log}_film_{name}.log', r'Fatal|Assertion|Ensure condition|LogSomaLiquid\w*: (Warning|Error)')
			if not any(re.search(r'in [1-9]\d* frames Unreal was still making', l) for l in said):
				break
		pictures = sorted(shots.glob('*.png'))
		fine = bool(pictures) and not any(re.search(BAD, l) for l in said)
		to.parent.mkdir(parents=True, exist_ok=True)
		made = fine and moving(pictures, to, told.quality)
		print(f'film ({name}): {"right" if fine else "wrong"}, {len(pictures)} pictures' + (f', {to} ({to.stat().st_size // 1000} kB)' if made else f' in {shots}: nothing here makes a moving picture of them' if fine else '') + own(ended, said))
		if made:
			shutil.rmtree(shots)
		wrong += not made
	return 1 if wrong else 0


if __name__ == '__main__':
	sys.exit(main())
