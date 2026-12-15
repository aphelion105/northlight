"""Query a WowClient64 PDB for struct layouts, enums, global data and functions.

    python scripts/pdb_query.py PDB struct Name...   member offsets with resolved types
    python scripts/pdb_query.py PDB enum Name...     enumerators
    python scripts/pdb_query.py PDB data REGEX       global variables: RVA, name, type
    python scripts/pdb_query.py PDB func REGEX       functions: RVA, Class::name

Names are full C++ names (`gxvk::vk::pipelines::detail::PerDrawData`). RVAs are relative
to the exe's load address. Runs llvm-pdbutil from tools/llvm-mingw-*/bin or PATH.
Findings are recorded in docs/investigations/wowclient64-pdb-20261215.md."""
import glob, os, re, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def pdbutil():
    found = sorted(glob.glob(os.path.join(ROOT, 'tools', 'llvm-mingw-*', 'bin', 'llvm-pdbutil*')))
    return found[-1] if found else shutil.which('llvm-pdbutil') or sys.exit('llvm-pdbutil not found')


def dump(pdb, what):
    return subprocess.run([pdbutil(), 'dump', what, pdb], capture_output=True, text=True,
                          encoding='utf-8', errors='replace', check=True).stdout


def sections(pdb):
    text = dump(pdb, '-section-headers')
    vas = re.findall(r'^\s*([0-9A-F]+) virtual address', text, re.M)
    return {i + 1: int(v, 16) for i, v in enumerate(vas)}


class Types:
    def __init__(self, pdb):
        text = dump(pdb, '-types')
        self.recs = {}
        for m in re.finditer(r'^\s*(0x[0-9A-F]+) \| (LF_\w+) \[size = \d+\](.*?)(?=^\s*0x[0-9A-F]+ \| LF_|\Z)',
                             text, re.M | re.S):
            self.recs[int(m.group(1), 16)] = (m.group(2), m.group(3))

    def name(self, ref, depth=0):
        m = re.match(r'0x([0-9A-F]+)(?: \((.*)\))?$', ref.strip())
        if not m:
            return ref.strip()
        if m.group(2):
            return m.group(2)
        kind, body = self.recs.get(int(m.group(1), 16), ('?', ''))
        if depth > 6:
            return ref
        named = re.search(r'`([^`]*)`', body.split('\n')[0])
        inner = r'(0x[0-9A-F]+(?: \([^)]*\))?)'
        if kind in ('LF_STRUCTURE', 'LF_CLASS', 'LF_UNION', 'LF_ENUM'):
            return named.group(1) if named else ref
        if kind == 'LF_POINTER':
            return self.name(re.search('referent = ' + inner, body).group(1), depth + 1) + '*'
        if kind == 'LF_MODIFIER':
            return self.name(re.search('referent = ' + inner, body).group(1), depth + 1)
        if kind == 'LF_ARRAY':
            a = re.search(r'size: (\d+), .*element type: ' + inner, body)
            return f'{self.name(a.group(2), depth + 1)}[{a.group(1)} bytes]'
        if kind == 'LF_BITFIELD':
            b = re.search(r'type = ' + inner + r', bit offset = (\d+), # bits = (\d+)', body)
            return f'{self.name(b.group(1), depth + 1)} : bits {b.group(2)}+{b.group(3)}'
        return kind

    def find_all(self, name, kinds):
        """Every full definition of `name`. Translation units built with different header
        states leave several conflicting layouts in this PDB (CGWorldFrame has three)."""
        out = []
        for kind, body in self.recs.values():
            head = re.search(r'`([^`]*)`', body.split('\n')[0])
            if kind in kinds and head and head.group(1) == name and 'forward ref' not in body:
                out.append(body)
        return out

    def find(self, name, kinds):
        found = self.find_all(name, kinds)
        return found[0] if found else None

    def fields(self, body):
        fl = re.search(r'field list: (0x[0-9A-F]+)', body)
        return self.recs.get(int(fl.group(1), 16), ('', ''))[1] if fl else ''

    def struct(self, name):
        layouts = {}
        for body in self.find_all(name, ('LF_STRUCTURE', 'LF_CLASS', 'LF_UNION')):
            layouts.setdefault(self.layout(body), body)
        if not layouts:
            print(f'== {name}: not found')
        if len(layouts) > 1:
            print(f'!! {name} has {len(layouts)} conflicting layouts in this PDB; '
                  'check which one the code you care about was compiled with')
        for rows, body in layouts.items():
            print(f'== {name} sizeof {re.search(r"sizeof (\d+)", body).group(1)}')
            for off, member, t in rows[:-1]:
                print(f'  {off:7d} 0x{off:05X}  {member:36s} {t}')

    def layout(self, body):
        fb, rows = self.fields(body), []
        for f in re.finditer(r'- LF_BCLASS\s+type = ([^,]+), offset = (\d+)', fb):
            rows.append((int(f.group(2)), '<base>', self.name(f.group(1))))
        for f in re.finditer(r'- LF_MEMBER \[name = `([^`]*)`, Type = ([^,]+), offset = (\d+)', fb):
            rows.append((int(f.group(3)), f.group(1), self.name(f.group(2))))
        return tuple(sorted(rows, key=lambda r: r[0])) + (('sizeof', re.search(r'sizeof (\d+)', body).group(1)),)

    def enum(self, name):
        body = self.find(name, ('LF_ENUM',))
        if not body:
            print(f'== {name}: not found')
            return
        print(f'== enum {name}')
        for e in re.finditer(r'- LF_ENUMERATE \[(.*?) = (-?\d+)\]', self.fields(body)):
            print(f'  {e.group(2):>10}  {e.group(1)}')


def data(pdb, rx):
    types, sect = Types(pdb), sections(pdb)
    for m in re.finditer(r'S_[GL]DATA32 \[size = \d+\] `([^`]*)`\s*\n\s*type = (.*?), addr = (\d+):(\d+)',
                         dump(pdb, '-globals')):
        if re.search(rx, m.group(1)):
            print(f'  RVA 0x{sect.get(int(m.group(3)), 0) + int(m.group(4)):08X}  {m.group(1)} : {types.name(m.group(2))}')


def func(pdb, rx):
    sect = sections(pdb)
    for m in re.finditer(r'S_PUB32 \[size = \d+\] `([^`]*)`\s*\n\s*flags = function[^,]*, addr = (\d+):(\d+)',
                         dump(pdb, '-publics')):
        q = re.match(r'\?([^@?]+)@([^@]+)@', m.group(1))
        pretty = f'{q.group(2)}::{q.group(1)}' if q else m.group(1)
        if re.search(rx, pretty):
            print(f'  RVA 0x{sect.get(int(m.group(2)), 0) + int(m.group(3)):08X}  {pretty}')


if __name__ == '__main__':
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    pdb, cmd, args = sys.argv[1], sys.argv[2], sys.argv[3:]
    if cmd == 'struct':
        t = Types(pdb)
        for a in args:
            t.struct(a)
    elif cmd == 'enum':
        t = Types(pdb)
        for a in args:
            t.enum(a)
    elif cmd == 'data':
        data(pdb, args[0])
    elif cmd == 'func':
        func(pdb, args[0])
    else:
        sys.exit(__doc__)
