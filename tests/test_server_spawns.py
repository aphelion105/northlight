#!/usr/bin/env python3
"""Server-spawned static gameobjects (shop signs) from an AzerothCore world SQL dump become cache casters."""
import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import server_spawns


GAMEOBJECT = """CREATE TABLE `gameobject` (
  `guid` int unsigned NOT NULL,
  `id` int unsigned NOT NULL DEFAULT '0',
  `map` smallint unsigned NOT NULL DEFAULT '0',
  `zoneId` smallint unsigned NOT NULL DEFAULT '0',
  `areaId` smallint unsigned NOT NULL DEFAULT '0',
  `spawnMask` tinyint unsigned NOT NULL DEFAULT '1',
  `phaseMask` int unsigned NOT NULL DEFAULT '1',
  `position_x` float NOT NULL DEFAULT '0',
  `position_y` float NOT NULL DEFAULT '0',
  `position_z` float NOT NULL DEFAULT '0',
  `orientation` float NOT NULL DEFAULT '0',
  `rotation0` float NOT NULL DEFAULT '0',
  `rotation1` float NOT NULL DEFAULT '0',
  `rotation2` float NOT NULL DEFAULT '0',
  `rotation3` float NOT NULL DEFAULT '0',
  `Comment` text,
  PRIMARY KEY (`guid`)
) ENGINE=InnoDB;
INSERT INTO `gameobject` VALUES
(26285,25328,0,1519,0,1,1,-8869.5,606.2,96.9,0.5,0,0,0.247404,0.968912,NULL),
(26300,25328,0,1519,0,1,1,-8869.5,606.2,96.9,1.5707964,0,0,0,0,'no rotation, it\\'s, odd'),
(37042,180407,0,1519,0,1,1,-8880,560,92.5,0,0,0,0,1,NULL),
(26310,24388,0,1519,0,1,1,-8880,560,99.6,0,0,0,0,1,NULL),
(50000,25328,1,0,0,1,1,1500,-4400,20,0,0,0,0,1,NULL),
(50001,25328,13,0,0,1,1,0,0,0,0,0,0,0,1,NULL),
(50002,63195,0,1519,0,1,1,-8870,600,97,0,0,0,0,1,NULL),
(50003,99999,0,1519,0,1,1,-8870,600,97,0,0,0,0,1,NULL);
"""
TEMPLATE = """CREATE TABLE `gameobject_template` (
  `entry` int unsigned NOT NULL DEFAULT '0',
  `type` tinyint unsigned NOT NULL DEFAULT '0',
  `displayId` int unsigned NOT NULL DEFAULT '0',
  `name` varchar(100) NOT NULL DEFAULT '',
  `IconName` varchar(100) NOT NULL DEFAULT '',
  `size` float NOT NULL DEFAULT '1',
  PRIMARY KEY (`entry`)
) ENGINE=InnoDB;
INSERT INTO `gameobject_template` VALUES
(25328,5,751,'Pestle\\'s Apothecary','',1.5),
(180407,5,6399,'G_Pumpkin_03','',1),
(24388,7,622,'Stone Bench','',1),
(63195,5,681,'Stormwind Visitor\\'s Center','',1),
(99999,5,4242,'No model','',1);
"""
EVENTS = """CREATE TABLE `game_event_gameobject` (
  `eventEntry` tinyint NOT NULL,
  `guid` int unsigned NOT NULL,
  PRIMARY KEY (`guid`,`eventEntry`)
) ENGINE=InnoDB;
INSERT INTO `game_event_gameobject` VALUES
(12,37042);
"""
POOLS = """CREATE TABLE `pool_gameobject` (
  `guid` int unsigned NOT NULL DEFAULT '0',
  `pool_entry` int unsigned NOT NULL DEFAULT '0',
  `chance` float unsigned NOT NULL DEFAULT '0',
  `description` varchar(255) DEFAULT NULL,
  PRIMARY KEY (`guid`)
) ENGINE=InnoDB;
INSERT INTO `pool_gameobject` VALUES
(50002,1,0,'pooled sign');
"""
MODELS = {751: 'world\\generic\\human\\passive doodads\\signs\\apothecarysign.m2',
          6399: 'world\\generic\\pumpkin03.m2', 622: 'world\\generic\\bench.m2', 681: 'world\\generic\\visitorsign.m2'}


class ServerSpawns(unittest.TestCase):
    def tables(self):
        return {name: server_spawns.table(text.splitlines(True), name) for name, text in
                (('gameobject', GAMEOBJECT), ('gameobject_template', TEMPLATE),
                 ('game_event_gameobject', EVENTS), ('pool_gameobject', POOLS))}

    def test_rows_by_column_name_with_quoted_commas_and_escapes(self):
        rows = self.tables()['gameobject']
        self.assertEqual(len(rows), 8)
        self.assertEqual(rows[0]['guid'], 26285)
        self.assertAlmostEqual(rows[0]['position_x'], -8869.5)
        self.assertEqual(rows[1]['Comment'], "no rotation, it's, odd")
        self.assertIsNone(rows[0]['Comment'])
        self.assertEqual(self.tables()['gameobject_template'][0]['name'], "Pestle's Apothecary")

    def test_only_static_generic_continent_spawns_outside_events_and_pools(self):
        spawns = server_spawns.select(self.tables(), MODELS)
        guids = sorted(uid & ~server_spawns.SERVER_UID for tile in spawns.values() for uid, *_ in tile)
        # 37042: Hallow's End (event); 26310: a bench (type 7); 50001: map 13 (not a continent);
        # 50002: pooled; 50003: no display model.
        self.assertEqual(guids, [26285, 26300, 50000])

    def test_spawn_lands_in_its_tile_with_its_position_scale_and_rotation(self):
        spawns = server_spawns.select(self.tables(), MODELS)
        x, y = math.floor((17066.666 - 606.2) / 533.3333), math.floor((17066.666 + 8869.5) / 533.3333)
        tile = {uid & ~server_spawns.SERVER_UID: rest for uid, *rest in spawns[('azeroth', x, y)]}
        self.assertIn(26285, tile)
        self.assertIn(('kalimdor', *server_spawns.tile_of(1500, -4400)), spawns)
        path, matrix, translation = tile[26285]
        self.assertEqual(path, MODELS[751])
        self.assertEqual(translation, (-8869.5, 606.2, 96.9))
        # The stored quaternion (0, 0, sin(.25), cos(.25)) turns +X by 0.5 rad about Z; the template size scales it.
        forward = [row[0] for row in matrix]
        self.assertAlmostEqual(forward[0], 1.5 * math.cos(0.5), places=4)
        self.assertAlmostEqual(forward[1], 1.5 * math.sin(0.5), places=4)
        self.assertAlmostEqual(forward[2], 0, places=6)

    def test_zero_quaternion_falls_back_to_orientation(self):
        spawns = server_spawns.select(self.tables(), MODELS)
        rest = {uid & ~server_spawns.SERVER_UID: rest for tile in spawns.values() for uid, *rest in tile}[26300]
        forward = [row[0] for row in rest[1]]
        self.assertAlmostEqual(forward[0], 0, places=4)
        self.assertAlmostEqual(forward[1], 1.5, places=4)

    def test_server_uids_never_collide_with_map_placements(self):
        spawns = server_spawns.select(self.tables(), MODELS)
        for tile in spawns.values():
            for uid, *_ in tile:
                self.assertGreater(uid, 0xffffffffffff)   # MDDF uids are 32-bit; WMO doodads are (root << 32) | index

    def core(self):
        core = fp.output_dir() / 'core'
        dump = core / 'data' / 'sql' / 'base' / 'db_world'
        dump.mkdir(parents=True, exist_ok=True)
        for name, text in (('gameobject', GAMEOBJECT), ('gameobject_template', TEMPLATE),
                           ('game_event_gameobject', EVENTS), ('pool_gameobject', POOLS)):
            (dump / f'{name}.sql').write_text(text)
        return core

    def test_exported_file_places_the_same_spawns_as_the_dump(self):
        core, shipped = self.core(), fp.output_dir() / 'server-spawns.tsv'
        server_spawns.export(core, shipped)
        self.assertEqual(server_spawns.place(server_spawns.rows(shipped), MODELS), server_spawns.select(self.tables(), MODELS))
        self.assertEqual(server_spawns.place(server_spawns.rows(core), MODELS), server_spawns.select(self.tables(), MODELS))
        # The digest follows the spawns, not where they came from: re-exporting the same dump rebuilds nothing.
        self.assertEqual(server_spawns.fingerprint(shipped), server_spawns.fingerprint(core))
        shipped.write_text(shipped.read_text().replace('96.9', '97.9'))
        self.assertNotEqual(server_spawns.fingerprint(shipped), server_spawns.fingerprint(core))

    def test_shipped_file_holds_the_stormwind_signs(self):
        rows = server_spawns.rows(server_spawns.SHIPPED)
        self.assertGreater(len(rows), 1000)
        self.assertIn(26285, {r['guid'] for r in rows if r['map'] == 0})   # Pestle's Apothecary, Trade District


if __name__ == '__main__':
    unittest.main()
