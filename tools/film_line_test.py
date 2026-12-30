"""The viewer's `film` line in every form AHDB may meet, from a stand-in viewer on the socket (no real viewer; close it first):
protocol 14 (arena -, no killfeed) and protocol 15 (a quoted arena name, offline or -, and killfeed), what is kept of it, and an older
library (schema 8) brought up to date.
    QT=<Qt>/msvc2022_64 python -I tools/film_line_test.py"""
import json, os, socket, sqlite3, subprocess, sys, tempfile, threading, time
QT = os.environ["QT"]
rel = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "Release")
work = tempfile.mkdtemp(prefix="ahdb_line_"); films = os.path.join(work, "films"); os.makedirs(films)
HEAD = "length 60.0 version 3.08.2 recorded 2026-12-25T18:59:22Z cut 0 terrain craterma"
ENDS = {"old.ahf": 'arena - recorder 7 "Pilot One"', "none.ahf": 'arena - recorder 7 "Pilot One" killfeed -',
        "offline.ahf": 'arena offline recorder 7 "Pilot One" killfeed on', "named.ahf": 'arena "Special Events 2" recorder 7 "Pilot One" killfeed off',
        "noid.ahf": 'arena "Late War" recorder - "-" killfeed on', "tricky.ahf": 'arena "The recorder 9 Arena" recorder 7 "Pilot One" killfeed off',
        "seaon.ahf": 'arena "Special Events1 Arena" recorder 7 "Pilot One" killfeed on', "seaold.ahf": 'arena "Special Events1 Arena" recorder - "" killfeed -',
        "offline2.ahf": 'arena offline recorder 7 "Pilot One" killfeed -',
        "broken.ahf": 'arena "Late War" recorder 7 "Pilot One" killfeed maybe'}
for i, n in enumerate(ENDS): open(os.path.join(films, n), "wb").write(b"stand-in %d" % i * 50)
def talk(c):
    now, buf = "", b""
    c.sendall(b"ahfilmclaude 15 port 48221\n.end\n")
    try:
        while d := c.recv(4096):
            buf += d
            while b"\n" in buf:
                l, buf = buf.split(b"\n", 1); l = l.decode().strip()
                if l.startswith("open "): now = l[5:]; r = "opened %s length 60.0 s in 0.1 s" % now
                elif l == "film": r = "film %s %s %s" % (now, HEAD, ENDS[os.path.basename(now.replace("\\", "/"))])
                elif l == "roster": r = 'player 7 "Pilot One" country Rooks plane "P-51D" first 1.0 last 59.0 squad "" recorder\n1 players'
                else: r = "ok"
                c.sendall((r + "\n.end\n").encode())
    except OSError: pass
srv = socket.create_server(("127.0.0.1", 48221))
def serve():
    while True: threading.Thread(target=talk, args=(srv.accept()[0],), daemon=True).start()
threading.Thread(target=serve, daemon=True).start()
fails = 0
def check(ok, what):
    global fails; fails += not ok; print(("PASS " if ok else "FAIL ") + what, flush=True)
pipe = "AHDB-line-%d" % os.getpid()
env = dict(os.environ, PATH=os.path.join(QT, "bin") + os.pathsep + os.environ["PATH"], AHDB_PIPE=pipe, AHDB_EVENTS_API="http://127.0.0.1:9", QT_QPA_PLATFORM="offscreen", QT_QPA_FONTDIR=r"C:\Windows\Fonts")
app = subprocess.Popen([os.path.join(rel, "AHDB.exe"), "--db", os.path.join(work, "lib.db"), "--pipe", pipe], env=env, stderr=subprocess.DEVNULL)
def call(method, **p):
    for _ in range(50):
        try:
            with open(r"\\.\pipe" + "\\" + pipe, "r+b", buffering=0) as f:
                f.write((json.dumps({"method": method, "params": p}) + "\n").encode()); b = b""
                while not b.endswith(b"\n"): b += f.read(65536)
                return json.loads(b)
        except FileNotFoundError: time.sleep(0.2)
    raise RuntimeError("AHDB didn't come up")
try:
    call("addFolder", path=films); r = call("index"); check(r["ok"], "indexing started")
    end = time.time() + 40
    while time.time() < end and call("status")["result"]["indexing"]["running"]: time.sleep(0.3)
    got = {os.path.basename(f["path"].replace("\\", "/")): f for f in call("films", limit=50)["result"]["films"]}
    for n, line in ENDS.items():
        if n == "broken.ahf": check(n not in got, "a line in no known form is refused, not half read"); continue
        f = got.get(n, {}); want = "" if n in ("noid.ahf", "seaold.ahf") else "Pilot One"
        check((f.get("map"), f.get("version"), f.get("recorder") or "") == ("craterma", "3.08.2", want), "read: %s -> %s" % (line, {k: f.get(k) for k in ("map", "version", "recorder")}))
    # What it says of the arena and the kill feed: (arena, a special event film, certainly one). None of these films has a kill message.
    KEPT = {"old.ahf": (None, True, False), "none.ahf": (None, True, False), "offline.ahf": ("Offline", False, False), "named.ahf": ("Special Events 2", True, True),
            "noid.ahf": ("Late War", False, False), "tricky.ahf": ("The recorder 9 Arena", True, True), "offline2.ahf": ("Offline", False, False), "seaon.ahf": ("Special Events1 Arena", True, False), "seaold.ahf": ("Special Events1 Arena", True, True)}
    def kept(): return {os.path.basename(f["path"].replace("\\", "/")): (f.get("arena"), f["eventFilm"], f["killersHidden"]) for f in call("films", limit=50)["result"]["films"]}
    for n, w in KEPT.items(): check(kept().get(n) == w, "kept: %s -> %s" % (n, kept().get(n)))
    st = call("status")["result"]
    check(st["arenas"] == ["Late War", "Offline", "Special Events 2", "Special Events1 Arena", "The recorder 9 Arena"] and st["counts"]["eventsUnmatched"] == 3, "the library's arenas, and 3 certain special events: %s" % st["arenas"])
    names = lambda **p: sorted(os.path.basename(f["path"].replace("\\", "/")) for f in call("films", limit=50, **p)["result"]["films"])
    check(names(arena="late war") == ["noid.ahf"] and names(arena="Nowhere") == [], "films by arena, any case")
    by = [f.get("arena") for f in call("films", limit=50, sort="arena")["result"]["films"]]
    check(by[:7] == ["Late War", "Offline", "Offline", "Special Events 2", "Special Events1 Arena", "Special Events1 Arena", "The recorder 9 Arena"] and not any(by[7:]), "sorted by arena, unknown last")
    check(sorted(names(eventFilms="unknown")) == ["named.ahf", "none.ahf", "old.ahf", "seaold.ahf", "seaon.ahf", "tricky.ahf"], "still to match: a special events arena, feed off, or an older film without kill messages")
    r = call("eventSuggest", film=got["noid.ahf"]["film"]); check(not r["ok"] and "kill feed on" in r["error"], "a film with the feed on has no event to match: " + r.get("error", "")[:50])
    q = {"sorties": call("sorties", everyone=True, arena="Late War"), "mine": call("sorties", pilot="Pilot One", arena="Late War"), "moments": call("search", arena="Late War")}
    check(all(x["ok"] for x in q.values()), "sorties and moments take the arena too")
    # A library from before (schema 8): the films that can say their arena are read again, the others are left alone.
    app.kill(); app.wait(); dbf = os.path.join(work, "lib.db"); d = sqlite3.connect(dbf)
    d.execute("ALTER TABLE films DROP COLUMN arena"); d.execute("ALTER TABLE films DROP COLUMN kill_feed"); d.execute("UPDATE meta SET value='8' WHERE key='schema_version'")
    d.execute("UPDATE films SET game_version='3.08.1' WHERE id=?", (got["old.ahf"]["film"],)); d.commit(); d.close()
    app = subprocess.Popen([os.path.join(rel, "AHDB.exe"), "--db", dbf, "--pipe", pipe], env=env, stderr=subprocess.DEVNULL)
    need = call("status")["result"]["counts"]["needFacts"]; check(need == len(KEPT) - 1, "an older library: %d films from 3.08.2 on to read again, the older one not" % need)
    call("index"); end = time.time() + 40
    while time.time() < end and call("status")["result"]["indexing"]["running"]: time.sleep(0.3)
    check(kept() == KEPT and call("status")["result"]["counts"]["needFacts"] == 0, "and Add new films fills them in")
finally: app.kill(); app.wait()
print("ALL PASS" if not fails else "%d FAILED" % fails); sys.exit(1 if fails else 0)
