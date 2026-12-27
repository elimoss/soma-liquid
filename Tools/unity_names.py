#!/usr/bin/env python3
"""Finds names that would clash when Unreal compiles several .cpp files of a module as one (its unity build).

    python3 Tools/unity_names.py [FOLDER ...]

What one file has for itself alone (in a namespace without a name, or static) must not have the name of what another file of the same module has for itself: the
two may be compiled together, and which are changes with the number of files. (Unreal compiles a file that has just been changed by itself, so whoever changes it does not see the clash.)
FOLDER: a module's folder with .cpp files. None given: every module of the plugin that this file lies in. It ends with 1 if there are any.
"""
import collections, re, sys
from pathlib import Path

WORDS = r'(?:(?:static|inline|constexpr|const|FORCEINLINE|thread_local|volatile|mutable)\s+)*'
TYPE = re.compile(WORDS + r'(?:struct|class|enum\s+class|enum|union)\s+([A-Za-z_]\w*)\s*(?::[^;{]*)?(\{|$)')
USING = re.compile(r'using\s+([A-Za-z_]\w*)\s*=')
# (a variable or a function: words of its type, its name, and then = ( { [ or ;)
THING = re.compile(WORDS + r'[A-Za-z_][\w:<>,\s\*&]*?[\s\*&]([A-Za-z_]\w*)\s*(=|\(|\{|\[|;)')
SPACE = re.compile(r'namespace\s*([A-Za-z_][\w:]*)?\s*(\{)?\s*$')
NOT = ('return', 'if', 'for', 'while', 'switch', 'case', '#', 'namespace', 'template', 'using', 'typedef', 'UE_', 'DEFINE_', 'DECLARE_', 'IMPLEMENT_', 'CSV_', 'TRACE_', '}', '{', ')', ']')


def plain(text):
	"""The code without its comments and what is in quotes, line by line as it was."""
	keep = lambda m: '""' if m[0][0] == '"' else "''" if m[0][0] == "'" else '\n' * m[0].count('\n')
	return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'', keep, text, flags=re.S)


def own(path):
	"""The names that a file has for itself alone: (name, line, the line's text)."""
	depth, unnamed, named, opens = 0, [], [], None
	for number, line in enumerate(plain(path.read_text(errors='replace')).splitlines(), 1):
		s = line.strip()
		here = bool(unnamed) and depth == unnamed[-1] + 1 and not any(n >= unnamed[-1] for n in named)
		if s and (here or depth == 0):
			m = (TYPE.match(s) or USING.match(s)) if here else None
			if not m and (here or s.startswith('static ')) and not s.startswith(NOT):
				m = THING.match(s)
			if m and m[1] not in ('operator', 'const', 'override'):
				yield m[1], number, s[:110]
		m = SPACE.match(s)
		if m:
			into = named if m[1] else unnamed
			if m[2]:
				into.append(depth)
				depth += 1
			else:
				opens = into
			continue
		for c in line:
			if c == '{':
				if opens is not None:
					opens.append(depth)
					opens = None
				depth += 1
			elif c == '}':
				depth -= 1
				for spaces in (unnamed, named):
					if spaces and spaces[-1] == depth:
						spaces.pop()


def main():
	here = Path(__file__).resolve().parent.parent
	folders = [Path(a) for a in sys.argv[1:]] or sorted((here / 'Source').glob('*/Private'))
	clashes = 0
	for folder in folders:
		has = collections.defaultdict(list)
		for path in sorted(folder.glob('*.cpp')):
			for name, number, text in own(path):
				has[name].append((path.name, number, text))
		for name, where in sorted(has.items()):
			if len({file for file, _, _ in where}) > 1:
				clashes += 1
				print(name)
				for file, number, text in where:
					print(f'    {file}:{number} {text}')
	print(f'{clashes} names that more than one file has for itself, in {len(folders)} modules')
	return 1 if clashes else 0


if __name__ == '__main__':
	sys.exit(main())
