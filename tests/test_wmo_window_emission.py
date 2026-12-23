#!/usr/bin/env python3
# northlight-test: requires=client,stormlib
"""Building windows that glow at night become night-only lights in front of the glass."""
import collections
import math
import struct
import sys
import unittest
from pathlib import Path
sys.path[:0]=[str(Path(__file__).resolve().parents[1]),str(Path(__file__).resolve().parents[1]/'renderer')]
import client_archives,mpq,northlight_paths as fp,wmo_window_emission as windows
from world_scene_builder import array,chunks,string,wmo_group

ROOT='world/wmo/azeroth/buildings/stormwind/stormwind.wmo'.replace('/',chr(92))
TRADE_DISTRICT=ROOT[:-4]+'_257.wmo'

class WmoWindows(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        client=fp.client_root();cls.archives=[]
        for path in client_archives.chain(client,'stock',client_archives.detect_locale(client)):
            cls.archives.append(mpq.Archive(path))
        cls.root=cls.read(ROOT);cls.group=cls.read(TRADE_DISTRICT)
        cls.materials=windows.candidates(cls.root)
        cls.lights=windows.analyze(cls.root,cls.group,cls.read,257)
    @classmethod
    def tearDownClass(cls):
        for archive in cls.archives:archive.close()
    @classmethod
    def read(cls,path):
        for archive in reversed(cls.archives):
            if archive.has(path):return archive.read(path)
        raise FileNotFoundError(path)
    def glass(self):
        """(centre, outward normal) of every glowing window triangle in the group."""
        sub={}
        for tag,data in chunks(wmo_group(self.group)[0]['MOGP'],68):sub.setdefault(tag,data)
        vertices=array(sub['MOVT'],0,len(sub['MOVT'])//12,'<3f');normals=array(sub['MONR'],0,len(vertices),'<3f')
        indices=[i[0] for i in array(sub['MOVI'],0,len(sub['MOVI'])//2,'<H')];result=[]
        for batch in array(sub['MOBA'],0,len(sub['MOBA'])//24,'<6hI3H2B'):
            if batch[11] not in self.materials:continue
            for i in range(batch[6],batch[6]+batch[7],3):
                tri=indices[i:i+3]
                result.append((tuple(sum(vertices[v][k] for v in tri)/3 for k in range(3)),
                               tuple(sum(normals[v][k] for v in tri)/3 for k in range(3))))
        return result
    def test_only_windows_that_glow_at_night_are_candidates(self):
        root=dict(chunks(self.root));self.assertTrue(self.materials)
        for index,texture in self.materials.items():
            flags,_,blend=struct.unpack_from('<3I',root['MOMT'],index*64)
            self.assertTrue(flags&0x10);self.assertEqual(blend,0);self.assertIn('window',texture.lower())
        self.assertFalse([t for t in self.materials.values() if 'lampglass' in t.lower()])
    def test_every_window_has_a_light_in_front_of_it(self):
        self.assertTrue(self.lights);glass=self.glass()
        for light in self.lights:
            centre,normal=min(glass,key=lambda g:math.dist(g[0],light[0]))
            self.assertLess(math.dist(centre,light[0]),1.)
            self.assertGreater(sum((light[0][k]-centre[k])*normal[k] for k in range(3)),.2)
        lit=sum(min(math.dist(c,l[0]) for l in self.lights)<windows.WINDOW_RANGE*.75 for c,_ in glass)
        self.assertGreater(lit,.95*len(glass))
        self.assertLess(len(self.lights),len(glass)/2)
    def test_lights_are_shadowed_night_only_and_unique(self):
        self.assertEqual({l[5:] for l in self.lights},{(3,windows.CAST_SHADOW|windows.NIGHT_ONLY)})
        self.assertEqual(len({l[4] for l in self.lights}),len(self.lights))
        self.assertTrue(all(0<=l[2]<l[3]<=windows.WINDOW_RANGE and max(l[1])>0 for l in self.lights))
        self.assertEqual(self.lights,windows.analyze(self.root,self.group,self.read,257))
    def test_enclosed_rooms_get_no_window_light(self):
        group=bytearray(self.group);at=group.index(b'PGOM')+16
        flags,=struct.unpack_from('<I',group,at);struct.pack_into('<I',group,at,flags&~0x48|0x2000)
        self.assertEqual(windows.analyze(self.root,bytes(group),self.read,257),[])
    def test_builder_adds_the_windows_to_the_building(self):
        import world_lights_builder as builder
        class Assets:
            read=staticmethod(self.read)
        lights,errors=builder.wmo_window_lights(Assets,ROOT,self.root)
        self.assertEqual(errors,[]);self.assertTrue(set(self.lights)<=set(lights))
        self.assertEqual(len({l[4] for l in lights}),len(lights))
        print('Stormwind window lights:',len(lights))

if __name__=='__main__':unittest.main()
