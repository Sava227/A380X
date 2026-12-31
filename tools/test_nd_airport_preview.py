"""Small deterministic tests; no simulator process or aircraft writes."""
import importlib.util
import json
import math
import os
import tempfile
import threading
import unittest
from http.server import ThreadingHTTPServer
from pathlib import Path
from urllib.error import HTTPError
from urllib.request import urlopen, Request

from nd_airport_preview import (project, unproject, flatten, convert, find_airport, scenery_sources, load_airports, amdb, add_buildings,
                                AirportProblem, CURVE_TOLERANCE_M, CURVE_MAX_DEPTH, _curve_endpoints)
from serve_xp_kit_nd_trial import Handler


FIXTURE = '''1 100 0 0 TEST Test Airport
1302 icao_code KTES
1302 iata_code TES
1302 datum_lat 43.0
1302 datum_lon 77.0
100 45 1 0 0.25 1 2 1 09 43.0 77.0 100 0 3 0 0 0 27 43.0 77.02 0 0 3 0 0 0
110 1 0.25 0 Main pavement
111 43.0 77.0
111 43.001 77.0
111 43.001 77.001
113 43.0 77.001
111 43.0002 77.0002
111 43.0002 77.0008
111 43.0008 77.0008
113 43.0008 77.0002
120 Centerline
112 43.0 77.0 43.0005 77.0005 1
116 43.001 77.001 43.0015 77.0005
1300 43.0005 77.0005 90 gate jets Gate A1
'''.splitlines()


class GeometryTests(unittest.TestCase):
    def setUp(self):
        self.airport = convert('KTES', FIXTURE, Path('/fixture/apt.dat'))

    def test_projection_roundtrip(self):
        for lat, lon in [(43,77), (43.02,77.04), (-20,179.99), (80,-170)]:
            origin = (lat-.01, lon-.01)
            restored = unproject(*project(lat,lon,origin),origin)
            self.assertAlmostEqual(restored[0],lon,places=8)
            self.assertAlmostEqual(restored[1],lat,places=8)

    def test_runway_dimensions_and_displacement(self):
        self.assertEqual(self.airport['runways'][0]['width_m'],45)
        length = self.airport['runways'][0]['length_m']
        self.assertTrue(1600 < length < 1700)
        thresholds = self.airport['features']['runwaythreshold']['features']
        self.assertAlmostEqual(math.hypot(*thresholds[0]['geometry']['coordinates']),100,places=5)
        self.assertEqual(thresholds[0]['properties']['lda'],round(length-100))
        self.assertEqual(thresholds[0]['properties']['idthr'],'09')

    def test_hole_preserved(self):
        rings = self.airport['features']['apronelement']['features'][0]['geometry']['coordinates']
        self.assertEqual(len(rings),2)
        for ring in rings:
            self.assertEqual(ring[0],ring[-1])
            self.assertEqual(len(ring),5)

    def test_bezier_and_open_end(self):
        line = self.airport['features']['taxiwayguidanceline']['features'][0]['geometry']['coordinates']
        self.assertGreater(len(line),9)
        self.assertEqual(line[0],project(43,77,self.airport['origin']))
        self.assertEqual(line[-1],project(43.001,77.001,self.airport['origin']))
        self.assertNotEqual(line[0],line[-1])
        self.assertEqual(flatten([],self.airport['origin'],False),[])

    def test_adaptive_curve_error_is_bounded_in_metres(self):
        # A 1 km cubic with a tight bend needs more than eight chords. Check
        # geometric error independently against a dense analytical reference.
        controls = [[0, 0], [0, 1000], [1000, 1000], [1000, 0]]
        line = [controls[0], *list(_curve_endpoints(*controls, CURVE_TOLERANCE_M, CURVE_MAX_DEPTH))]
        self.assertGreater(len(line),9)

        def distance(point, first, last):
            dx, dy = last[0] - first[0], last[1] - first[1]
            span = dx * dx + dy * dy
            ratio = max(0, min(1, ((point[0]-first[0])*dx + (point[1]-first[1])*dy) / span)) if span else 0
            return math.hypot(point[0]-first[0]-ratio*dx, point[1]-first[1]-ratio*dy)

        worst = 0
        for step in range(2001):
            t = step / 2000
            point = [(1-t)**3*controls[0][j] + 3*(1-t)**2*t*controls[1][j] +
                     3*(1-t)*t*t*controls[2][j] + t**3*controls[3][j] for j in (0,1)]
            worst = max(worst, min(distance(point, a, b) for a, b in zip(line, line[1:])))
        self.assertLessEqual(worst, CURVE_TOLERANCE_M)
        self.assertEqual(line[-1],controls[-1])

    def test_adaptive_straight_handles_do_not_oversample_or_lose_overshoot(self):
        straight = list(_curve_endpoints([0,0], [30,0], [70,0], [100,0], CURVE_TOLERANCE_M, CURVE_MAX_DEPTH))
        self.assertEqual(straight,[[100,0]])
        # Distance to the infinite chord alone would collapse this out-and-back.
        overshoot = list(_curve_endpoints([0,0], [300,0], [300,0], [100,0], CURVE_TOLERANCE_M, CURVE_MAX_DEPTH))
        self.assertGreater(max(point[0] for point in overshoot),200)
        self.assertEqual(overshoot[-1],[100,0])

    def test_adaptive_tessellation_is_bounded_for_pathological_handles(self):
        points = list(_curve_endpoints([0,0], [0,1e9], [1e9,1e9], [1e9,0], 1e-9, 3))
        self.assertEqual(len(points),2**3)
        for kwargs in ({'tolerance_m':0}, {'tolerance_m':float('nan')}, {'max_depth':CURVE_MAX_DEPTH+1}):
            with self.assertRaises(ValueError):
                flatten([(43,77),(43.001,77.001)],(43,77),False,**kwargs)

    def test_duplicate_vertices_removed_with_exact_closure_and_open_end(self):
        nodes = [(43,77),(43,77),(43.001,77),(43.001,77),(43.001,77.001)]
        line = flatten(nodes,(43,77),False)
        self.assertEqual(len(line),3)
        self.assertEqual(line[-1],project(*nodes[-1],(43,77)))
        ring = flatten(nodes+[(43,77),(43,77)],(43,77),True)
        self.assertEqual(len(ring),4)
        self.assertEqual(ring[0],ring[-1])
        self.assertTrue(all(math.dist(a,b) > 0 for a,b in zip(ring,ring[1:])))

    def test_source_paint_styles_and_names_remain_distinct(self):
        rows = FIXTURE + ['120 Sourced centerline','111 43.0 77.0 1 101',
                          '111 43.0001 77.0001 7','111 43.0002 77.0002 57',
                          '115 43.0003 77.0003']
        data = convert('KTES',rows,Path('/fixture/apt.dat'))
        lines = data['features']['taxiwayguidanceline']['features'][1:]
        self.assertEqual([line['properties']['source_line_codes'] for line in lines],[[1],[7],[57]])
        self.assertTrue(all(line['properties']['source_kind'] == 'xplane_painted_centerline' for line in lines))
        self.assertTrue(all(line['properties']['source_name'] == 'Sourced centerline' for line in lines))
        self.assertEqual(data['features']['apronelement']['features'][0]['properties']['source_name'],'Main pavement')
        # Source descriptions are not promoted to operational taxiway IDs.
        self.assertTrue(all('idlin' not in line['properties'] for line in lines))

    def test_apron_taxiway_shoulder_and_line_classes(self):
        rows = FIXTURE + ['110 1 0.25 0 Taxiway K','111 43.002 77.0','111 43.003 77.0','111 43.003 77.001','113 43.002 77.001',
                          '110 1 0.25 0 Cargo Ramp','111 43.004 77.0','111 43.005 77.0','111 43.005 77.001','113 43.004 77.001',
                          '120 Paint','111 43.0 77.0 2','111 43.0001 77.0 4','111 43.0002 77.0 60','115 43.0003 77.0']
        features = convert('KTES',rows,Path('/fixture/apt.dat'))['features']
        name = lambda layer: [f['properties'].get('source_name') for f in features[layer]['features'] if 'source_kind' not in f['properties']]
        self.assertEqual(name('apronelement'),['Main pavement','Cargo Ramp'])   # holds a stand / named
        self.assertEqual(name('taxiwayelement'),['Taxiway K'])
        self.assertEqual(len(features['taxiwayshoulder']['features']),2)   # Taxiway K and the runway
        kinds = {layer: [f['properties']['source_line_codes'] for f in features[layer]['features'] if f['properties'].get('source_name') == 'Paint']
                 for layer in ('taxiwayintersectionmarking','taxiwayholdingposition','taxiwayguidanceline')}
        self.assertEqual(kinds,{'taxiwayintersectionmarking':[[2]],'taxiwayholdingposition':[[4]],'taxiwayguidanceline':[[60]]})

    def test_runway_markings(self):
        # 09/27: 45 m wide, 1627 m, precision both ends, 100 m displaced 09 threshold.
        marks = self.airport['features']['runwaymarking']['features']
        boxes = [f['geometry']['coordinates'][0] for f in marks]
        widths = sorted({round(math.dist(b[0],b[3]),2) for b in boxes})
        self.assertEqual(widths,[.9,1.8,9])   # stripes + centreline, bars, aiming points
        bars = [b for b in boxes if round(math.dist(b[0],b[1])) == 30 and round(math.dist(b[0],b[3]),1) == 1.8]
        self.assertEqual(len(bars),24)   # 12 threshold bars at each end
        self.assertTrue(min(min(p[0] for p in b) for b in bars) > 100)   # 09 bars after the displaced threshold
        self.assertTrue(all(-22.5 <= p[1] <= 22.5 for b in boxes for p in b))

    def test_osm_buildings_cached_and_offline(self):
        square = lambda lat, lon, d: [{'lat': lat, 'lon': lon}, {'lat': lat+d, 'lon': lon}, {'lat': lat+d, 'lon': lon+d},
                                       {'lat': lat, 'lon': lon+d}, {'lat': lat, 'lon': lon}]
        queries = []

        def fetch(query, deadline):
            queries.append(query)
            if 'area[' in query:
                return []   # no aerodrome tag: the bounding box is asked next
            return [{'type': 'way', 'tags': {'aeroway': 'terminal'}, 'geometry': square(43.0005, 77.0005, .0005)},
                    {'type': 'way', 'tags': {'building': 'hangar'}, 'geometry': square(43.002, 77.002, .0005)},
                    {'type': 'way', 'tags': {'building': 'shed'}, 'geometry': square(43.003, 77.003, .0005)},
                    {'type': 'way', 'tags': {'building': 'yes'}, 'geometry': square(43.004, 77.004, .00005)},   # 20 m2
                    {'type': 'relation', 'tags': {'building': 'yes'}, 'members': [
                        {'type': 'way', 'role': 'outer', 'geometry': square(43.005, 77.005, .0005)},
                        {'type': 'way', 'role': 'inner', 'geometry': square(43.0051, 77.0051, .0001)}]}]

        with tempfile.TemporaryDirectory(prefix='a380-nd-osm-') as directory:
            offline = convert('KTES', FIXTURE, Path('/fixture/apt.dat'))
            self.assertEqual(add_buildings(offline, directory, lambda query, deadline: None), 0)
            self.assertFalse(list(Path(directory).iterdir()))   # a failure is not cached
            airport = convert('KTES', FIXTURE, Path('/fixture/apt.dat'))
            self.assertEqual(add_buildings(airport, directory, fetch), 3)
            self.assertEqual(len(queries), 2)
            kinds = [f['properties']['plysttyp'] for f in airport['features']['verticalpolygonalstructure']['features']]
            self.assertEqual(kinds, [1, 4, 4])
            again = convert('KTES', FIXTURE, Path('/fixture/apt.dat'))
            self.assertEqual(add_buildings(again, directory, None), 3)   # from the cache, no query
            json.dumps(amdb(again, 'EPSG:4326'), allow_nan=False)
            # On Windows both NDs can ask at the same time, and the disk can be full: nobody loses the buildings, or even the map, for it
            real, second = Path.replace, []

            def replace(temporary, cache):   # the other ND's reader is done just before
                Path.replace = real
                second.append(add_buildings(convert('KTES', FIXTURE, Path('/fixture/apt.dat')), directory + '/both', fetch))
                return real(temporary, cache)
            Path.replace = replace
            try:
                self.assertEqual((add_buildings(convert('KTES', FIXTURE, Path('/fixture/apt.dat')), directory + '/both', fetch), second), (3, [3]))
            finally:
                Path.replace = real
            self.assertEqual([path.name for path in Path(directory, 'both').iterdir()], ['KTES.json'])
            self.assertEqual(add_buildings(convert('KTES', FIXTURE, Path('/fixture/apt.dat')), directory + '/KTES.json/no folder', fetch), 3)

    def test_xwb_geometry(self):
        """XWB build_geo port: runway ends, apron by stand, line classes, stand box / label / lead-in, vacate points."""
        network = ['1201 43.0 77.01 both 1 rwy_a', '1201 43.0 77.011 both 2 rwy_b', '1201 43.0006 77.0105 both 3 off',
                   '1202 1 2 twoway runway 09/27', '1202 1 3 twoway taxiway_E B1', '1202 3 2 twoway taxiway_E B1',
                   '1300 43.0009 77.0009 0 gate heavy|jets 12A', '1300 43.0009 77.00092 0 gate heavy|jets 12B',
                   '120 hold', '111 43.0001 77.003 4', '115 43.0001 77.004 4']
        x = convert('KTES', FIXTURE + network, Path('/fixture/apt.dat'))['xwb']
        r = x['rwys'][0]
        self.assertEqual((r['id1'], r['id2'], r['disp1'], r['w']), ('09', '27', 100.0, 45.0))
        self.assertTrue(1600 < math.hypot(r['x2'] - r['x1'], r['y2'] - r['y1']) < 1700)
        self.assertEqual(x['polys'][0][0], 1)                 # holds a stand: apron
        self.assertEqual(len(x['polys'][0]), 3)               # outer ring + hole
        self.assertEqual(len(x['hold']), 1)
        self.assertTrue(x['cl'])                              # painted centreline (+ stand lead-ins)
        self.assertEqual([l[2] for l in x['stand_lbls']], ['Gate A1', '12A_12B'])   # MARS pair shares one label
        self.assertTrue(all(len(a) >= 6 for a in x['stand_areas']))
        self.assertEqual([v[4] for v in x['vac']], ['B1', 'B1'])   # each edge with one end on the runway, 81 m apart
        for vx, vy, ux, uy, _ in x['vac']:
            self.assertAlmostEqual(math.hypot(ux, uy), 1, places=2)
            self.assertGreater(uy, 0)                         # pointing off the runway (north)
        self.assertEqual([e[5] for e in x['edges'] if e[4]], ['09/27'])

    def test_metadata_stands_and_wgs84(self):
        self.assertEqual(self.airport['catalogue']['name'],'Test Airport')
        self.assertEqual(self.airport['stands'][0]['name'],'Gate A1')
        self.assertEqual(len(self.airport['source_block_sha256']),64)
        arp = amdb(self.airport,'EPSG:4326')['aerodromereferencepoint']['features'][0]['geometry']['coordinates']
        self.assertEqual(arp,[77,43])
        self.assertEqual(self.airport['features']['aerodromereferencepoint']['features'][0]['geometry']['coordinates'],[0,0])
        json.dumps(amdb(self.airport,'EPSG:4326'),allow_nan=False)

    def test_roadway_and_unknown_styles_are_not_taxi_routes(self):
        rows = FIXTURE + ['120 Road markings','111 43.0 77.0 20','115 43.001 77.001',
                          '120 Unknown marking','111 43.0 77.0 25','115 43.001 77.001']
        data = convert('KTES',rows,Path('/fixture/apt.dat'))
        self.assertEqual(len(data['features']['taxiwayguidanceline']['features']),1)
        # A split handle must not introduce an out-and-back curve.
        nodes = [(43,77,43.0005,77.0005),(43,77),(43.001,77.001)]
        self.assertEqual(len(flatten(nodes,(43,77),False)),2)

    def test_alias_and_eof(self):
        with tempfile.TemporaryDirectory(prefix='a380-nd-parser-') as directory:
            file = Path(directory)/'apt.dat'
            file.write_text('I\n1200 Generated test\n'+'\n'.join(FIXTURE))
            self.assertEqual(find_airport('KTES',[file]),(FIXTURE,file))   # by its ICAO code
            self.assertEqual(find_airport('TEST',[file]),(FIXTURE,file))   # by X-Plane's own

    def test_whitespace_and_comments(self):
        rows = [row.replace('100 45','  100\t45') for row in FIXTURE]+['# a scenery comment']
        self.assertEqual(convert('KTES',rows,Path('/fixture/apt.dat'))['runways'],self.airport['runways'])

    def test_atc_taxi_geometry_excludes_runway_truck_and_dangling_edges(self):
        rows = FIXTURE+['1201 43.0 77.0 both 0','1201 43.001 77.001 both 1',
                        '1202 0 1 twoway taxiway_D A','1202 0 1 twoway runway 09/27',
                        '1206 0 1 twoway Road','1202 0 999 twoway taxiway A']
        data = convert('KTES',rows,Path('/fixture/apt.dat'))
        # Painted centrelines exist, so the edge only carries the name (an unfilled line taxiway element).
        edges = [f for f in data['features']['taxiwayelement']['features'] if f['properties'].get('source_kind') == 'xplane_atc_taxi_edge']
        self.assertEqual(len(edges),1)
        self.assertEqual(edges[0]['geometry']['type'],'LineString')
        # The edge midpoint lies on the apron (it holds Gate A1): a light 18 m (class D) lane over it.
        lanes = [f for f in data['features']['taxiwayelement']['features'] if f['properties'].get('source_kind') == 'xplane_apron_taxi_lane']
        self.assertEqual(len(lanes),1)
        lane = lanes[0]['geometry']['coordinates'][0]
        self.assertAlmostEqual(math.dist(lane[0],lane[3]),18,places=6)
        self.assertEqual(edges[0]['properties']['idlin'],'A')
        self.assertEqual(edges[0]['geometry']['coordinates'][0],[0,0])

    def test_runway_exits_from_the_atc_network(self):
        # 09/27 runs east along 43.0 N (about 1627 m). B5 leaves it 813 m from the 09 threshold northbound and
        # continues 60 m to B; an unnamed stub, a runway edge and an edge staying on the runway give no exit.
        rows = FIXTURE+['1201 43.0 77.01 both 10','1201 43.0006 77.0105 both 11','1201 43.0011 77.0106 both 12',
                        '1201 43.0 77.015 both 13','1201 43.0005 77.015 both 14','1201 43.0 77.005 both 15',
                        '1202 10 11 twoway taxiway_E B5','1202 11 12 twoway taxiway_E B',
                        '1202 13 14 twoway taxiway','1202 15 10 twoway runway 09/27','1202 15 13 twoway taxiway C']
        data = convert('KTES',rows,Path('/fixture/apt.dat'))
        exits = data['features']['runwayexitline']['features']
        self.assertEqual([e['properties']['idlin'] for e in exits],['B5'])
        line = exits[0]['geometry']['coordinates']
        self.assertEqual(exits[0]['properties']['feattype'],19)
        self.assertEqual(exits[0]['properties']['idrwy'],'09.27')
        self.assertEqual(len(line),3)
        self.assertAlmostEqual(line[0][1],0,delta=1)               # starts on the centreline
        self.assertAlmostEqual(line[0][0],project(43.0,77.01,(43.0,77.0))[0],delta=.01)
        self.assertGreater(line[-1][1],100)                         # leaves to the north

    def test_scenery_priority_and_disabled_pack(self):
        with tempfile.TemporaryDirectory(prefix='a380-nd-priority-') as directory:
            root = Path(directory)
            for pack in ['Custom Scenery/First','Custom Scenery/Disabled','Global Scenery/Global Airports']:
                folder = root/pack/'Earth nav data'
                folder.mkdir(parents=True)
                (folder/'apt.dat').write_text('\n'.join(FIXTURE)+'\n99\n')
            (root/'Custom Scenery/scenery_packs.ini').write_text(
                'SCENERY_PACK Custom Scenery/First/\nSCENERY_PACK_DISABLED Custom Scenery/Disabled/\nSCENERY_PACK *GLOBAL_AIRPORTS*\n')
            sources = scenery_sources(root)
            self.assertEqual(len(sources),2)
            airports = load_airports(('KTES',),root)
            self.assertIn('Custom Scenery/First',airports['KTES']['source'])
            with self.assertRaises(AirportProblem) as problem:
                load_airports(('MISSING',),root)
            self.assertEqual(problem.exception.reason,'missing')

    def test_the_right_one_of_several_airports_with_a_code(self):
        """A heliport with this local code, a closed airport that keeps its code, a set of vehicles: none of them is shown instead."""
        def airport(code, name, *more, runway=True):
            return [f'1 10 0 0 {code} {name}', *more, FIXTURE[5] if runway else '102 H1 43.0 77.0 0 20 20 1 0 0 0.25 0', '']
        with tempfile.TemporaryDirectory(prefix='a380-nd-codes-') as directory:
            vehicles, fields, nowhere = files = [Path(directory)/f'{n}.dat' for n in range(3)]
            vehicles.write_text('\n'.join(['I', '1200', '', *airport('ABCD', 'Vehicles', '1302 icao_code ABCD', runway=False), '99']))
            fields.write_bytes('\r\n'.join(['I', '1200', '', *airport('HELI', '[H] Hospital', '1302 local_code ABCD'), *airport('OLD1', '[X] Old Field', '1302 icao_code ABCD'),
                                            *airport('NEW1', 'Aéroport Neuf', '1302 icao_code ABCD'), *airport('LOCA', 'Strip', '1302 local_code EFGH'), '99']).encode('latin-1'))
            for code, name in (('ABCD', 'Aéroport Neuf'), ('OLD1', '[X] Old Field'), ('HELI', '[H] Hospital'), ('EFGH', 'Strip')):
                rows, source = find_airport(code, files)
                self.assertEqual((rows[0].split(' ', 5)[5], source), (name, fields))
            for sources, code, reason in (([vehicles, nowhere], 'ABCD', 'runway'), ([vehicles, nowhere], 'ZZZZ', 'missing'), ([fields], 'ZZZZ', 'broken')):
                if reason == 'broken':
                    fields.chmod(0)
                    if not hasattr(os, 'geteuid') or not os.geteuid():
                        continue   # Windows, or somebody who may read everything
                with self.assertRaises(AirportProblem) as problem:
                    find_airport(code, sources)
                self.assertEqual(problem.exception.reason, reason)
            fields.chmod(0o600)

    def test_damaged_rows_take_only_themselves_away(self):
        damaged = ['100 45 1 0 0.25 1 2 1 10', FIXTURE[5].replace('100 45', '100 nan'), FIXTURE[5].replace('77.02', '77.6'), '110', '111 43.0', '111 x 77', '113 1e999 77', '120', '112 43 77 43', '115',
                   '1201 43.0 77.0', '1202 5', '1202 5 6 twoway', '1300', '1300 43.0 77.0 north gate jets N', '1300 43.0 500 0 gate jets W', '1301', '1302', '1302 datum_lat x', '1050 1', 'x y z']
        data = convert('KTES', FIXTURE + damaged, Path('/fixture/apt.dat'))
        self.assertEqual((data['features'], data['xwb']), (self.airport['features'], self.airport['xwb']))
        self.assertEqual(convert('KTES', ['1', *FIXTURE[1:]], Path('/fixture/apt.dat'))['xwb'], self.airport['xwb'])
        with self.assertRaises(AirportProblem) as problem:
            convert('KTES', FIXTURE[:5] + damaged, Path('/fixture/apt.dat'))
        self.assertEqual(problem.exception.reason, 'runway')

    def test_reference_point_far_away_is_not_used(self):
        rows = [row.replace('datum_lat 43.0', 'datum_lat 13.0') for row in FIXTURE]
        self.assertEqual(convert('KTES', rows, Path('/fixture/apt.dat'))['catalogue']['coordinates'], {'lat': 43.0, 'lon': 77.0})   # the runway's first end

    def test_same_name_at_both_ends(self):
        rows = [row.replace(' 27 43.0', ' 09 43.0') for row in FIXTURE]
        data = convert('KTES', rows, Path('/fixture/apt.dat'))
        one, two = (f['geometry']['coordinates'] for f in data['features']['runwaythreshold']['features'])
        self.assertGreater(math.dist(one, two), 1400)
        self.assertEqual((data['xwb']['rwys'][0]['disp1'], data['xwb']['rwys'][0]['disp2']), (100, 0))

    def test_outlines_that_are_none(self):
        """Two points are no pavement, and a line that does not close is no hole."""
        rows = FIXTURE + ['110 1 0.25 0 Two points', '111 43.0 77.01', '113 43.0 77.011', '110 1 0.25 0 Open hole', '111 43.002 77.0', '111 43.003 77.0', '113 43.003 77.001',
                          '111 43.0025 77.0002', '111 43.0026 77.0002', '115 43.0026 77.0003']
        self.assertEqual([len(poly) - 1 for poly in convert('KTES', rows, Path('/fixture/apt.dat'))['xwb']['polys']], [2, 1])

    def test_lead_in_lines(self):
        """Where nothing is painted: one for the places A, B and C of a stand, one each for two stands on the same axis."""
        def lines(*metres):
            stands = [f'1300 {43.001 + m / 111195:.8f} 77.005 0 gate jets {n}' for n, m in enumerate(metres)]
            return len(convert('KTES', FIXTURE[:6] + stands, Path('/fixture/apt.dat'))['xwb']['cl'])
        self.assertEqual([lines(0), lines(0, 9, 18), lines(0, 100)], [1, 1, 2])

    def test_worker(self):
        """Windows gets the whole map; the Mac asks for the buildings alone, later, and gets the same ones."""
        path = Path(__file__).resolve().parents[1]/'native/avionics/xp-kit-nd/airport_worker.py'
        spec = importlib.util.spec_from_file_location('airport_worker', path)
        worker = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(worker)
        with tempfile.TemporaryDirectory(prefix='a380-nd-worker-') as directory:
            root = Path(directory)
            scenery, kept = root/'Global Scenery/Global Airports/Earth nav data/apt.dat', root/worker.BUILDINGS/'KTES.json'
            for file in (scenery, kept):
                file.parent.mkdir(parents=True)
            scenery.write_text('\n'.join(FIXTURE)+'\n99\n')
            kept.write_text(json.dumps({'buildings': [{'terminal': True, 'ring': [[43, 77], [43.001, 77], [43.001, 77.001], [43, 77]]}]}))   # so nobody is asked
            whole = worker.main([directory, 'KTES'])
            self.assertEqual(whole['xwb'], self.airport['xwb'])
            self.assertEqual(list(whole['wgs84']), ['aerodromereferencepoint'])
            self.assertEqual(whole['wgs84']['aerodromereferencepoint'], amdb(self.airport, 'EPSG:4326')['aerodromereferencepoint'])
            houses = worker.main(['--buildings', directory, 'KTES', '43', '77', *map(str, self.airport['around'])])
            same = lambda features: [(f['geometry'], f['properties']['plysttyp']) for f in features]   # not the running number, nothing asks for it
            self.assertEqual((len(houses), same(houses)), (1, same(whole['metric']['verticalpolygonalstructure']['features'])))
            self.assertEqual(worker.main([directory, 'ZZZZ']), {'problem': 'missing: in no scenery pack'})
            for wrong in ([], [directory], [directory, 'KT;S'], [directory, 'KTES', '43'], ['--buildings', directory, 'KTES', '43', '77']):
                with self.assertRaises(SystemExit):
                    worker.main(wrong)

    def test_surroundings_for_the_buildings(self):
        south, west, north, east = self.airport['around']
        self.assertTrue(42.99 < south <= 43 and 76.99 < west <= 77 and 43.001 <= north < 43.02 and 77.02 <= east < 77.04, self.airport['around'])
        far = convert('KTES', FIXTURE + ['1300 12.0 -100.0 0 gate jets Lost'], Path('/fixture/apt.dat'))
        self.assertEqual(far['around'], self.airport['around'])   # one stand with a wrong place is no reason to ask for half the world

    def test_http_read_only_boundary(self):
        server = ThreadingHTTPServer(('127.0.0.1',0),Handler)
        server.airports = {'KTES':self.airport}
        worker = threading.Thread(target=server.serve_forever,daemon=True)
        worker.start()
        base = f'http://127.0.0.1:{server.server_port}'
        try:
            with urlopen(base+'/airports?q=tes') as response:
                self.assertEqual(len(json.load(response)),1)
                self.assertEqual(response.headers['Cache-Control'],'no-store')
                self.assertIn("connect-src 'self'",response.headers['Content-Security-Policy'])
            with urlopen(base+'/geometry/KTES') as response:
                self.assertNotIn('features',json.load(response))
            for target, method, status in [('/bridge.js','POST',501),('/snapshot','GET',404),
                                           ('/ND/../../../native/avionics/a380x_avionics.c','GET',404),('/geometry/NONE','GET',404)]:
                with self.assertRaises(HTTPError) as error:
                    urlopen(Request(base+target,method=method))
                self.assertEqual(error.exception.code,status)
        finally:
            server.shutdown()
            server.server_close()
            worker.join()


if __name__ == '__main__':
    unittest.main()
