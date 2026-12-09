#!/usr/bin/env python3
"""
Feedback simulator for RailControl with a virtual control.

The virtual control does not report any feedbacks, so trains in automode never
arrive. This script reads the layout from the RailControl database, places locos
on blocks, starts automode and then follows the log: every time a loco heads to
a new track via a route, the train "drives" it by setting the feedbacks of the
route's tracks and of the destination block.

Works for any layout, e.g. a Win-Digipet import. Needs python3 and the RailControl
instance running with its working directory DIR (railcontrol.sqlite and
railcontrol.log in it).

usage: rc_sim.py DIR [--url URL] [--locos N] [--duration S] [--step S] [--seed N]
"""
import argparse
import collections
import random
import re
import sqlite3
import sys
import threading
import time
import urllib.parse
import urllib.request

OBJ_LOCO, OBJ_TRACK, OBJ_FEEDBACK, OBJ_ROUTE, OBJ_MULTIPLE_UNIT = 1, 2, 3, 6, 13
MULTIPLE_UNIT_PREFIX = 0x8000  # loco ID of a multiple unit in the web interface
REL_MULTIPLE_UNIT_LOCO = OBJ_MULTIPLE_UNIT << 3
REL_TRACK_FEEDBACK = (OBJ_TRACK << 3) + 1
REL_ROUTE_AT_LOCK = OBJ_ROUTE << 3

BAD = re.compile(r': (Error|Warning): ')


def parse(obj):
    out = {}
    for part in obj.split(';'):
        if '=' in part:
            k, v = part.split('=', 1)
            out[k] = v
    return out


class Layout:
    def __init__(self, db):
        con = sqlite3.connect('file:' + db + '?mode=ro', uri=True)
        self.locos, self.tracks, self.feedbacks, self.routes = {}, {}, {}, {}
        for otype, oid, name, obj in con.execute('SELECT objecttype, objectid, name, object FROM objects'):
            target = {OBJ_LOCO: self.locos, OBJ_TRACK: self.tracks,
                      OBJ_FEEDBACK: self.feedbacks, OBJ_ROUTE: self.routes}.get(otype)
            if otype == OBJ_MULTIPLE_UNIT:
                target, oid = self.locos, oid | MULTIPLE_UNIT_PREFIX
            if target is not None:
                d = parse(obj)
                d['name'] = name
                target[oid] = d
        self.track_fb = collections.defaultdict(list)
        self.route_tracks = collections.defaultdict(list)
        self.multiple_unit_locos = set()
        rows = con.execute('SELECT type, objectid1, objecttype2, objectid2, priority FROM relations ORDER BY priority')
        for rtype, id1, otype2, id2, _ in rows:
            if rtype == REL_TRACK_FEEDBACK and otype2 == OBJ_FEEDBACK:
                self.track_fb[id1].append(id2)
            elif rtype == REL_ROUTE_AT_LOCK and otype2 == OBJ_TRACK:
                self.route_tracks[id1].append(id2)
            elif rtype == REL_MULTIPLE_UNIT_LOCO and otype2 == OBJ_LOCO:
                self.multiple_unit_locos.add(id2)
        con.close()
        self.route_by_name = {r['name']: rid for rid, r in self.routes.items()}
        self.track_by_name = {t['name']: tid for tid, t in self.tracks.items()}
        self.auto = {rid: r for rid, r in self.routes.items() if r.get('automode') == '1'}

    def blocks(self):
        """tracks that are start and destination of automode routes"""
        starts = collections.Counter(int(r['fromTrack']) for r in self.auto.values())
        ends = {int(r['toTrack']) for r in self.auto.values()}
        return [t for t, _ in starts.most_common() if t in ends]


class Sim:
    def __init__(self, args):
        self.url = args.url
        self.step = args.step
        self.layout = Layout(args.dir + '/railcontrol.sqlite')
        self.logfile = args.dir + '/railcontrol.log'
        self.lock = threading.Lock()
        self.stop_event = threading.Event()
        self.queues = {}
        self.driven = collections.Counter()
        self.route_count = collections.Counter()
        self.problems = []
        self.route_log = []

    def get(self, timeout=10, **params):
        url = self.url + '?' + urllib.parse.urlencode(params)
        with urllib.request.urlopen(url, timeout=timeout) as r:
            return r.read().decode('utf-8', 'replace')

    def feedback(self, fid, on):
        self.get(cmd='feedbackstate', feedback=fid, state='occupied' if on else 'free')

    def place(self, nr_locos, seed, first_tracks=()):
        lay = self.layout
        rnd = random.Random(seed)
        # multiple units first, their locos are not placed on their own
        locos = sorted(l for l in lay.locos if l not in lay.multiple_unit_locos and l < MULTIPLE_UNIT_PREFIX)
        rnd.shuffle(locos)
        locos = sorted(l for l in lay.locos if l >= MULTIPLE_UNIT_PREFIX) + locos
        placed = []
        tracks = [lay.track_by_name[name] for name in first_tracks]
        tracks += [t for t in lay.blocks() if t not in tracks]
        for loco, track in zip(locos, tracks):
            route = next(r for r in lay.auto.values() if int(r['fromTrack']) == track)
            orientation = 'true' if route.get('fromorientation') == '1' else 'false'
            self.get(cmd='tracksetloco', track=track, loco=loco)
            self.get(cmd='trackorientation', track=track, orientation=orientation)
            for f in lay.track_fb[track]:
                self.feedback(f, True)
            placed.append((lay.locos[loco]['name'], track))
            if len(placed) == nr_locos:
                break
        return placed

    def drive(self, loco):
        lay = self.layout
        while not self.stop_event.is_set():
            with self.lock:
                rid = self.queues[loco].popleft() if self.queues[loco] else None
            if rid is None:
                time.sleep(0.2)
                continue
            r = lay.routes[rid]
            frm, to = int(r['fromTrack']), int(r['toTrack'])
            dest_fb = lay.track_fb[to]
            inner = [t for t in lay.route_tracks[rid] if t not in (frm, to)]
            time.sleep(self.step)
            inner_fb = []
            for t in inner:
                for f in lay.track_fb[t]:
                    if f not in dest_fb and f not in inner_fb:
                        self.feedback(f, True)
                        inner_fb.append(f)
                time.sleep(self.step / 2)
            # the head of the train enters the destination: reduce, creep, stop
            order = [int(r.get(k, 0)) for k in ('feedbackIdReduced', 'feedbackIdCreep', 'feedbackIdStop')]
            order = [f for f in order if f] or dest_fb
            for f in order:
                self.feedback(f, True)
                time.sleep(self.step)
            for f in dest_fb:
                if f not in order:
                    self.feedback(f, True)
            # the end of the train has left start and route
            for f in lay.track_fb[frm] + inner_fb:
                if f not in dest_fb:
                    self.feedback(f, False)
            time.sleep(self.step)
            with self.lock:
                self.driven[loco] += 1
                self.route_count[rid] += 1

    def routes_in(self, text):
        """route names in the text after ' via ', longest names first (names contain spaces)"""
        found = []
        for name in sorted(self.layout.route_by_name, key=len, reverse=True):
            pos = text.find(name)
            if pos >= 0:
                found.append((pos, self.layout.route_by_name[name]))
                text = text[:pos] + '\0' * len(name) + text[pos + len(name):]
        return [rid for _, rid in sorted(found)]

    def run(self, nr_locos, duration, seed, first_tracks=(), stall_s=60, journey=0, after='stop'):
        lay = self.layout
        log = open(self.logfile, encoding='utf-8', errors='replace')
        log.seek(0, 2)
        placed = self.place(nr_locos, seed, first_tracks)
        loco_names = {name for name, _ in placed}
        self.queues = {name: collections.deque() for name in loco_names}
        last = dict.fromkeys(loco_names)
        threads = [threading.Thread(target=self.drive, args=(n,), daemon=True) for n in loco_names]
        for t in threads:
            t.start()
        self.get(cmd='booster', on='true')
        for number, (name, track) in enumerate(placed):
            if journey and number == 0:
                # the first placed loco drives the journey, it has to be placed on its start track
                answer = self.get(cmd='locostartjourney', track=track, journey=journey, after=after)
                print(f'journey {journey} ({after}) with {name}:', re.sub(r'<[^>]*>', '', answer).strip(), flush=True)
            else:
                self.get(cmd='trackstartloco', track=track)
        print('placed:', ', '.join(f'{n} on {lay.tracks[t]["name"]}' for n, t in placed), flush=True)
        heading = re.compile(r'^\S+ \S+: Info: (.+?): (?:Heading to .+? via |Fahre via )(.+)$')
        end = time.time() + duration
        loco_last = dict.fromkeys(loco_names, time.time())
        stalled = {}
        while time.time() < end:
            for n, t in loco_last.items():
                if n not in stalled and time.time() - t > stall_s:
                    stalled[n] = time.strftime('%H:%M:%S')
            line = log.readline()
            if not line:
                time.sleep(0.1)
                continue
            m = heading.match(line.rstrip('\n'))
            if m and m.group(1) in loco_names:
                loco = m.group(1)
                new = self.routes_in(m.group(2))
                if last[loco] in new:
                    new = new[new.index(last[loco]) + 1:]
                loco_last[loco] = time.time()
                stalled.pop(loco, None)
                for rid in new:
                    self.route_log.append(f'{line[11:19]} {loco}: {lay.routes[rid]["name"]}')
                    last[loco] = rid
                    with self.lock:
                        self.queues[loco].append(rid)
            elif BAD.search(line):
                self.problems.append(line.strip()[11:])
        # stop all: the locos drive to their destination, keep simulating meanwhile
        stopper = threading.Thread(target=lambda: self.get(cmd='stopall', timeout=120), daemon=True)
        stopper.start()
        stopper.join(120)
        self.stop_event.set()
        self.report(stalled)

    def report(self, stalled):
        lay = self.layout
        print('\n'.join(self.route_log))
        print('\n=== routes driven per loco:', dict(self.driven))
        unused = sorted(lay.auto[r]['name'] for r in lay.auto if r not in self.route_count)
        print(f'=== automode routes driven: {len(lay.auto) - len(unused)} of {len(lay.auto)}')
        print('=== stalled locos (no new route for 60 s):', stalled or 'none')
        print('=== problems:', len(self.problems))
        for p in collections.Counter(self.problems).most_common(30):
            print(f'  {p[1]}x {p[0]}')
        print('=== automode routes never driven:')
        for name in unused:
            print('  ' + name)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dir', help='working directory of the RailControl instance')
    ap.add_argument('--url', default='http://localhost:8082/')
    ap.add_argument('--locos', type=int, default=3)
    ap.add_argument('--duration', type=int, default=300, help='seconds')
    ap.add_argument('--step', type=float, default=1.0, help='seconds between feedback events')
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--place', action='append', default=[], metavar='TRACK',
                    help='place a loco on this track first (repeatable)')
    ap.add_argument('--journey', type=int, default=0, metavar='ID',
                    help='the loco placed first drives this journey instead of automode')
    ap.add_argument('--after', default='stop', choices=('stop', 'automode', 'repeat'),
                    help='what the journey loco does after the journey')
    args = ap.parse_args()
    sim = Sim(args)
    if not sim.layout.auto:
        sys.exit('no automode routes in the database')
    unknown = [t for t in args.place if t not in sim.layout.track_by_name]
    if unknown:
        sys.exit('unknown tracks: ' + ', '.join(unknown))
    sim.run(args.locos, args.duration, args.seed, args.place, journey=args.journey, after=args.after)


if __name__ == '__main__':
    main()
