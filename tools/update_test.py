"""The update check, against a stand-in for GitHub (nothing goes online): when the button shows, and exactly what is sent.
    QT=<Qt>/msvc2022_64 python -I tools/update_test.py"""
import concurrent.futures, http.server, json, os, re, subprocess, sys, tempfile, threading, time
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."); rel = os.path.join(root, "build", "Release")
mine = re.search(r"project\(ahdb VERSION (\S+)", open(os.path.join(root, "CMakeLists.txt")).read())[1]
a, b, c = map(int, mine.split(".")); newer = "%d.%d.%d" % (a, b, c + 1)
replies, seen = {}, []            # by path: every case has its own, so they can run side by side
class Stand(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        seen.append((self.path, {k.lower(): v for k, v in self.headers.items()}))
        reply = replies[self.path]; self.send_response(reply[0]); self.send_header("Content-Length", str(len(reply[1]))); self.end_headers(); self.wfile.write(reply[1])
    def log_message(self, *x): pass
srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Stand); threading.Thread(target=srv.serve_forever, daemon=True).start()
fails = 0
def check(ok, what):
    global fails; fails += not ok; print(("PASS " if ok else "FAIL ") + what, flush=True)
def run(url, n):
    pipe = "AHDB-update-%d-%d" % (os.getpid(), n); work = tempfile.mkdtemp(prefix="ahdb_update_")
    env = dict(os.environ, PATH=os.path.join(os.environ["QT"], "bin") + os.pathsep + os.environ["PATH"], QT_QPA_PLATFORM="offscreen", QT_QPA_FONTDIR=r"C:\Windows\Fonts")
    env.pop("AHDB_UPDATE_API", None)
    if url: env["AHDB_UPDATE_API"] = url
    app = subprocess.Popen([os.path.join(rel, "AHDB.exe"), "--db", os.path.join(work, "lib.db"), "--pipe", pipe], env=env, stderr=subprocess.DEVNULL)
    try:
        end, st, up = time.time() + 15, None, 0
        while time.time() < end:
            try:
                with open(r"\\.\pipe" + "\\" + pipe, "r+b", buffering=0) as f:
                    f.write(b'{"method": "status", "params": {}}\n'); buf = b""
                    while not buf.endswith(b"\n"): buf += f.read(65536)
                st = json.loads(buf)["result"]; up = up or time.time()
                asked = [x for x in seen if url and url.endswith(x[0])]
                if st["update"] or time.time() > up + (0.7 if asked else 3): break
            except OSError: pass
            time.sleep(0.2)
        return st
    finally: app.kill(); app.wait()
base = "http://127.0.0.1:%d" % srv.server_address[1]
tag = lambda t: json.dumps({"tag_name": t, "html_url": "https://example.com/not-ours"}).encode()
cases = ((200, tag("v" + newer), newer, "a newer release"), (200, tag("v%d.%d" % (a, b + 1)), "%d.%d" % (a, b + 1), "a newer one with a short number"),
        (200, tag("v" + mine), "", "the same version"), (200, tag("v0.0.9"), "", "an older one"), (200, tag("latest"), "", "a tag with no number"),
        (200, b"<html>", "", "an answer that isn't JSON"), (404, b"{}", "", "no release yet (404)"))
replies.update({"/%d" % i: k[:2] for i, k in enumerate(cases)})
with concurrent.futures.ThreadPoolExecutor(5) as pool:
    got = [pool.submit(run, base + "/%d" % i, i) for i in range(len(cases))]; off = pool.submit(run, "http://127.0.0.1:9/none", 8); none = pool.submit(run, None, 9)
for (code, body, want, what), g in zip(cases, got):
    st = g.result(); check(st is not None and st["update"] == want, "%s: %s" % (what, "button for " + want if want else "no button"))
check(sorted(x[0] for x in seen) == sorted(replies), "one request each start, and none from a test's own window (%d for %d)" % (len(seen), len(cases)))
sent = seen[0][1]; extra = set(sent) - {"host", "user-agent", "accept", "accept-encoding", "accept-language", "connection"}
check(sent.get("user-agent") == "AHDB/" + mine and sent.get("accept-language") == "en" and not extra, "only the program's name and version are sent: %s" % sent)
st = off.result(); check(st is not None and st["update"] == "", "offline: no button, and the program works")
check(none.result()["update"] == "", "a test's own window: no button")
print("ALL PASS" if not fails else "%d FAILED" % fails); sys.exit(1 if fails else 0)
