"""The viewer's `film` line in every form AHDB may meet, from a stand-in viewer on the socket (no real viewer; close it first):
protocol 14 (arena -, no killfeed) and protocol 15 (a quoted arena name, offline or -, and killfeed). No released game writes
an arena yet, so no real film has a named one.
    QT=<Qt>/msvc2022_64 python -I tools/film_line_test.py"""
import json, os, socket, subprocess, sys, tempfile, threading, time
QT = os.environ["QT"]
rel = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "Release")
work = tempfile.mkdtemp(prefix="ahdb_line_"); films = os.path.join(work, "films"); os.makedirs(films)
HEAD = "length 60.0 version 3.08.2 recorded 2026-12-25T18:59:22Z cut 0 terrain craterma"
ENDS = {"old.ahf": 'arena - recorder 7 "Pilot One"', "none.ahf": 'arena - recorder 7 "Pilot One" killfeed -',
        "offline.ahf": 'arena offline recorder 7 "Pilot One" killfeed on', "named.ahf": 'arena "Special Events 2" recorder 7 "Pilot One" killfeed off',
        "noid.ahf": 'arena "Late War" recorder - "-" killfeed on', "tricky.ahf": 'arena "The recorder 9 Arena" recorder 7 "Pilot One" killfeed off',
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
env = dict(os.environ, PATH=os.path.join(QT, "bin") + os.pathsep + os.environ["PATH"], AHDB_PIPE=pipe, QT_QPA_PLATFORM="offscreen", QT_QPA_FONTDIR=r"C:\Windows\Fonts")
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
        f = got.get(n, {}); want = "" if n == "noid.ahf" else "Pilot One"
        check((f.get("map"), f.get("version"), f.get("recorder") or "") == ("craterma", "3.08.2", want), "read: %s -> %s" % (line, {k: f.get(k) for k in ("map", "version", "recorder")}))
finally: app.kill(); app.wait()
print("ALL PASS" if not fails else "%d FAILED" % fails); sys.exit(1 if fails else 0)
