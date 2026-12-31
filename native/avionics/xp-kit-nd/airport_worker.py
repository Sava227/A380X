#!/usr/bin/env python3
"""One-shot scenery reader, launched off the simulator thread by the local helper.

airport_worker.py X-Plane-directory ICAO
    the whole map (Windows), or {"problem": "runway: ..."} when there is none; the page tells the pilot why
airport_worker.py --buildings X-Plane-directory ICAO latitude longitude south west north east
    only the buildings (Mac, where airport-reader.js makes the map): the origin of that map and its surroundings"""
import json
import re
import sys
from pathlib import Path
from nd_airport_preview import AirportProblem, load_airports, amdb, add_buildings, buildings_of

BUILDINGS = 'Output/caches/A380X OANS buildings'   # OpenStreetMap, asked on the first visit only


def main(arguments):
    only_buildings = arguments[:1] == ['--buildings']
    directory, icao, *where = arguments[only_buildings:] if len(arguments) - only_buildings >= 2 else ('', '')
    if not re.fullmatch(r'[A-Z0-9_-]{2,16}', icao) or len(where) != 6 * only_buildings:
        raise SystemExit('Expected X-Plane directory and airport identifier')
    root = Path(directory)
    if only_buildings:
        latitude, longitude, *around = map(float, where)
        return buildings_of(icao, (latitude, longitude), around, root / BUILDINGS) or []
    try:
        airport = load_airports((icao,), root)[icao]
    except AirportProblem as problem:
        return {'problem': f'{problem.reason}: {problem}'}
    add_buildings(airport, root / BUILDINGS)
    return {'catalogue': airport['catalogue'], 'metric': amdb(airport, ''), 'xwb': airport['xwb'],
            'wgs84': amdb(airport, 'EPSG:4326', ('aerodromereferencepoint',)),   # the only one the page asks for in degrees
            'source': airport['source'], 'source_block_sha256': airport['source_block_sha256'], 'limitations': airport['limitations']}


if __name__ == '__main__':
    print(json.dumps(main(sys.argv[1:]), allow_nan=False))
