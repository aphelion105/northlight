"""List the static shadow casters the world cache holds around a world position.

Diagnostic for docs/plans/sign-static-shadows-20261214.md: which model instances (M2 doodads,
WMO doodads, WMO roots) the FGS3 tiles place near a point, and how many triangles each cached
model kept after the builder's caster rules. Optional --names resolves model keys from a list of
candidate client paths (key = sha256('FGS3-v1:' + path)).

    python scripts/probe_static_casters.py --map Azeroth --at -8890 577 99 --radius 40
"""
import argparse,hashlib,math,pathlib,struct,sys

CATEGORY={0:'terrain',1:'m2',2:'wmo',3:'wmo_doodad'}

def model_counts(models,key):
    path=models/(key.hex()+'.fgs')
    if not path.is_file():return None
    with path.open('rb') as stream:
        magic,version,nv,nt,nm=struct.unpack('<4s4I',stream.read(20))
    return (nv,nt,nm) if magic==b'FGS2' else None

def instances(root,mapname):
    for tile in sorted((root/mapname).glob('*.fg3')):
        data=tile.read_bytes();magic,version,count=struct.unpack_from('<4sII',data)
        if magic!=b'FGS3' or version!=3:continue
        for key,uid,category,*values in struct.iter_unpack('<32sQI18f',data[12:12+116*count]):
            yield tile.name,key,uid,category,values[0:3],values[3:6],values[15:18]

def distance(point,low,high):
    return math.sqrt(sum(max(low[k]-point[k],0,point[k]-high[k])**2 for k in range(len(point))))

def main():
    parser=argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--cache',default=str(pathlib.Path(__file__).resolve().parents[1]/'..'/'..'/'..'/'..'/'Games'/'wow64'/'world-cache'))
    parser.add_argument('--map',default='Azeroth')
    parser.add_argument('--at',type=float,nargs=3,required=True,metavar=('X','Y','Z'))
    parser.add_argument('--radius',type=float,default=40)
    parser.add_argument('--names',help='file of candidate client model paths, one per line')
    parser.add_argument('--all',action='store_true',help='include terrain and WMO roots')
    args=parser.parse_args()
    root=pathlib.Path(args.cache);models=root/'models'
    if not (root/args.map).is_dir():sys.exit(f'no map folder {root/args.map}')
    names={}
    if args.names:
        for line in pathlib.Path(args.names).read_text(errors='replace').splitlines():
            path=line.strip().replace('/','\\')
            if path:names[hashlib.sha256(('FGS3-v1:'+path).encode()).digest()]=path
    found=[]
    for tile,key,uid,category,low,high,translation in instances(root,args.map):
        if not args.all and category not in (1,3):continue
        d=distance(args.at,low,high)
        if d<=args.radius:found.append((d,tile,key,uid,category,low,high))
    found.sort()
    print(f'{len(found)} instances within {args.radius:g} of {args.at}')
    for d,tile,key,uid,category,low,high in found:
        counts=model_counts(models,key)
        size='x'.join(f'{high[k]-low[k]:.1f}' for k in range(3))
        kept='model file missing' if counts is None else f'vertices={counts[0]} triangles={counts[1]} materials={counts[2]}'
        print(f'{d:6.1f} {CATEGORY.get(category,category):10} tile={tile} uid={uid:#x} size={size} z={low[2]:.1f}..{high[2]:.1f} '
              f'{kept} key={key.hex()[:16]} {names.get(key,"")}')

if __name__=='__main__':main()
