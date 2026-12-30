"""Which films are added, by their files' dates, and in which order, with a stand-in viewer on the socket (no real viewer; close it first).
    QT=<Qt>/msvc2022_64 python -I tools/add_range_test.py"""
import datetime, json, os, shutil, socket, subprocess, sys, tempfile, threading, time
QT = os.environ["QT"]
rel = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "Release")
work = tempfile.mkdtemp(prefix="ahdb_range_"); films = os.path.join(work, "films"); os.makedirs(os.path.join(films, "sub"))
today = datetime.datetime.now().replace(hour=12)
AGE = {"a_old.ahf": 1500, "b_new.ahf": 2, "c_mid.ahf": 200, "sub/d_newest.ahf": 0, "e_year.ahf": 300, "z_week.ahf": 7}   # days ago
def put(name, age, body):
    p = os.path.join(films, name); open(p, "wb").write(body); t = (today - datetime.timedelta(days=age)).timestamp(); os.utime(p, (t, t))
for i, (n, age) in enumerate(AGE.items()): put(n, age, b"stand-in %d" % i * (50 + i))
opened = []
def talk(c):
    now, buf = "", b""
    c.sendall(b"ahfilmclaude 15 port 48221\n.end\n")
    try:
        while d := c.recv(4096):
            buf += d
            while b"\n" in buf:
                l, buf = buf.split(b"\n", 1); l = l.decode().strip()
                if l.startswith("open "): now = l[5:]; opened.append(os.path.basename(now.replace("\\", "/"))); r = "opened %s length 60.0 s in 0.1 s" % now
                elif l == "film": r = 'film %s length 60.0 version 3.08.2 recorded 2026-12-25T18:59:22Z cut 0 terrain craterma arena "Late War" recorder 7 "Pilot One" killfeed on' % now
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
pipe = "AHDB-range-%d" % os.getpid()
env = dict(os.environ, PATH=os.path.join(QT, "bin") + os.pathsep + os.environ["PATH"], AHDB_EVENTS_API="http://127.0.0.1:9", AHDB_FSOSTATS="none", QT_QPA_PLATFORM="offscreen", QT_QPA_FONTDIR=r"C:\Windows\Fonts")
def start(): return subprocess.Popen([os.path.join(rel, "AHDB.exe"), "--db", os.path.join(work, "lib.db"), "--pipe", pipe], env=env, stderr=subprocess.DEVNULL)
def call(method, **p):
    for _ in range(50):
        try:
            with open(r"\\.\pipe" + "\\" + pipe, "r+b", buffering=0) as f:
                f.write((json.dumps({"method": method, "params": p}) + "\n").encode()); b = b""
                while not b.endswith(b"\n"): b += f.read(65536)
                return json.loads(b)
        except FileNotFoundError: time.sleep(0.2)
    raise RuntimeError("AHDB didn't come up")
def index(**p):
    opened.clear(); r = call("index", **p)
    if not r["ok"]: return r
    end = time.time() + 40
    while time.time() < end and call("status")["result"]["indexing"]["running"]: time.sleep(0.2)
    return call("status")["result"]["indexing"]
def have(): return sorted(os.path.basename(f["path"]) for f in call("films", limit=50)["result"]["films"])
def day(ago): return (today - datetime.timedelta(days=ago)).strftime("%Y-%m-%d")
app = start()
try:
    call("addFolder", path=films)
    check(call("status")["result"]["addRange"] == {}, "all films, unless he chooses")
    for bad in ({"from": "last week"}, {"from": day(1), "to": day(9)}): check(not call("setAddRange", **bad)["ok"] and call("status")["result"]["addRange"] == {}, "refused: %s" % bad)
    check(call("setAddRange", months=6)["ok"], "the last 6 months"); app.kill(); app.wait(); app = start()
    check(call("status")["result"]["addRange"] == {"months": 6}, "still chosen after a restart")
    ix = index(); check(opened == ["d_newest.ahf", "b_new.ahf", "z_week.ahf"], "newest first, the older ones not opened: %s" % opened)
    check((ix["left"], ix["leftNewer"], ix["failed"]) == (3, 0, 0), "3 left out")
    # Films in the library stay in it when they are outside the dates, also after being moved.
    call("setAddRange", to=day(100)); shutil.move(os.path.join(films, "z_week.ahf"), os.path.join(films, "sub", "moved.ahf"))
    put("f_today.ahf", 0, b"new film" * 90); ix = index()
    check(sorted(opened) == ["a_old.ahf", "c_mid.ahf", "e_year.ahf"] and opened[0] == "c_mid.ahf", "up to a date: only those before it: %s" % opened)
    check(have() == ["a_old.ahf", "b_new.ahf", "c_mid.ahf", "d_newest.ahf", "e_year.ahf", "moved.ahf"], "the others stay, one of them under its new name: %s" % have())
    check((ix["left"], ix["leftNewer"]) == (1, 1), "and he is told of the newer film left out")
    ix = index(**{"from": day(0)}); check(opened == ["f_today.ahf"] and call("status")["result"]["addRange"] == {"to": day(100)}, "dates for one run don't change the choice; the day itself counts")
    put("g_edge.ahf", 30, b"edge" * 70); put("h_out.ahf", 31, b"out" * 77); call("setAddRange", **{"from": day(30), "to": day(30)}); index(); check(opened == ["g_edge.ahf"], "from and to the same day: that day only: %s" % opened)
    call("setAddRange"); ix = index(); check(opened == ["h_out.ahf"] and ix["left"] == 0, "all again: the rest are added")
finally: app.kill(); app.wait()
print("ALL PASS" if not fails else "%d FAILED" % fails); sys.exit(1 if fails else 0)
