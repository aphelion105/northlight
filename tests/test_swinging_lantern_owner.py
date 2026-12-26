#!/usr/bin/env python3
# northlight-test: requires=client,stormlib
"""Stock lantern posts give the swinging housing to their own lamp and keep the post as a caster."""
import sys
import unittest
from pathlib import Path

REPO=Path(__file__).resolve().parents[1]
sys.path[:0]=[str(REPO),str(REPO/'renderer')]
from world_scene_builder import Assets,Builder


class SwingingLantern(unittest.TestCase):
    def test_housing_is_owned_and_post_is_not(self):
        # The exact material flags and triangle count describe the stock M2s.
        # Installed replacement models can split the housing differently.
        assets=Assets(archives='stock')
        try:
            for name in (r'world\generic\human\passive doodads\lampposts\duskwoodlamppost.m2',
                         r'world\azeroth\elwynn\passivedoodads\lamppost\lamppost.m2'):
                with self.subTest(name):
                    _,triangles,materials=Builder(assets).m2(name)
                    tags={i:m[3] for i,m in enumerate(materials) if len(m)==4}
                    self.assertEqual(list(tags.values()),[0x801000])
                    housing=sum(t[3] in tags for t in triangles)
                    self.assertEqual(housing,12)
                    self.assertGreater(len(triangles),housing)
        finally:assets.close()


if __name__=='__main__':unittest.main()
