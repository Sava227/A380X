"""Fake Hoppie server on 127.0.0.1 + the checks of its log. Everything in it is made up."""
import concurrent.futures, http.server, os, ssl, subprocess, sys, tempfile, threading, time, urllib.parse
SPEED = 100.0
REAL_TIME = ("hang", "dns")            # how long X-Plane waits when it is left: the time limits must not help
CODE = "Fake.Code-Not_Real~123"
class Handler(http.server.BaseHTTPRequestHandler):
    log, scenario = [], ""
    def log_message(self, *a): pass
    def answer(self, body, status=200, head=()):
        data = body.encode()
        self.send_response(status)
        for k, v in head: self.send_header(k, v)
        self.send_header("Content-Length", str(len(data))); self.end_headers()
        try: self.wfile.write(data)
        except OSError: pass
    def raw(self, *parts, pause=0.0):           # an answer that ends when the connection does
        try:
            for part in parts: self.wfile.write(part.encode()); self.wfile.flush(); time.sleep(pause)
        except OSError: pass
        self.close_connection = True
    def do_POST(self): self.handle_one("POST", self.rfile.read(int(self.headers.get("Content-Length", 0))).decode())
    def do_GET(self): self.handle_one("GET", "")
    def handle_one(self, method, body):
        url = urllib.parse.urlsplit(self.path)
        q = dict(urllib.parse.parse_qsl(body or url.query, keep_blank_values=True))
        cls = type(self); cls.log.append((time.monotonic(), method, self.path, body, q)); s, n = cls.scenario, len(cls.log)
        if s in ("slow", "change"): time.sleep(1.2)
        if s == "hang": time.sleep(5)
        if s == "off": time.sleep(0.15)
        if s == "drip": return self.raw("HTTP/1.0 200 OK\r\n\r\nok ", *"{" * 40, pause=0.05)
        if s == "echo": return self.answer("error {illegal logon code " + q["logon"] + ", or " + q["logon"].upper() + "}")
        if s == "dead" or (s == "gone" and 4 <= n < 16): return self.answer("oops", 503)
        if s == "badcode": return self.answer("error {invalid logon code}")
        if s == "inuse": return self.answer("error {callsign already in use}")
        if s == "http500" or (s == "retry" and n in (1, 3)): return self.answer("oops", 500)
        if s == "garbage": return self.answer("<html><body>hotel login</body></html>")
        if s == "huge": return self.answer("ok " + "x" * 400000)
        if s == "redirect": return self.answer("", 302, [("Location", "/stolen")])
        if q.get("type") == "ping": return self.answer("ok {XXAA}" if q["packet"] == "XXAA" else "ok")
        if q.get("type") == "poll":
            polls = sum(1 for e in cls.log if e[4].get("type") == "poll")
            if polls == 1: return self.answer("ok {XXAA cpdlc {/data2/77//WU/OLD MESSAGE OF AN EARLIER FLIGHT}}")
            if s == "half" and polls == 2: return self.raw("HTTP/1.0 200 OK\r\n\r\nok {XXAA cpdlc {/data2/5//WU/CLIMB TO FL350}} {XXAA cpdlc {/data2/6//WU/DESCEND TO FL1")
            if s == "half" and polls == 3: return self.raw("HTTP/1.1 200 OK\r\nContent-Length: 500\r\n\r\nok {XXAA cpdlc {/data2/7//WU/DESCEND TO FL1}}")
            if s == "gone" and polls == 15: return self.answer("ok" + "".join(" {XXAA cpdlc {/data2/%d//NE/WAITED %d}}" % (i, i) for i in range(40)))
            if polls == 2: return self.answer("ok {XXAA cpdlc {/data2/0//NE/LOGON ACCEPTED}}")
        self.answer("ok")
class Server(http.server.ThreadingHTTPServer):
    def handle_error(self, request, client_address): pass          # a client that refuses the certificate
def certificate(folder, host):
    conf, cert = os.path.join(folder, "c.cnf"), os.path.join(folder, host + ".pem")
    with open(conf, "w") as f: f.write(f"[req]\ndistinguished_name=d\nx509_extensions=x\nprompt=no\n[d]\nCN={host}\n[x]\nsubjectAltName=DNS:{host}\nbasicConstraints=critical,CA:TRUE\n")
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-config", conf, "-keyout", cert + ".key", "-out", cert], check=True, capture_output=True)
    return cert
def run(binary, scenario, cert=None, trusted=False, library=None):
    H = type("H", (Handler,), {"log": [], "scenario": scenario})
    srv = Server(("127.0.0.1", 0), H)
    if cert:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert, cert + ".key"); srv.socket = ctx.wrap_socket(srv.socket, server_side=True, do_handshake_on_connect=False)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = f"https://localhost:{srv.server_port}" if cert else "http://a380x-test.invalid" if scenario == "dns" else f"http://127.0.0.1:{srv.server_port}"
    env = {**os.environ, "A380X_ACARS_TEST_URL": url, "A380X_ACARS_TEST_SPEED": "1" if scenario in REAL_TIME else str(SPEED), "FAKE_CODE": CODE}
    if trusted: env["A380X_ACARS_TEST_CA"] = cert
    if library: env["DYLD_INSERT_LIBRARIES"] = library
    r = subprocess.run([binary, scenario], env=env, capture_output=True, text=True, timeout=60)
    srv.shutdown(); log = H.log
    problems = [] if r.returncode == 0 else [f"exit {r.returncode}"]
    def need(ok, what):
        if not ok: problems.append(what)
    need(CODE not in r.stdout + r.stderr, "the code was printed")
    times = [e[0] for e in log]; polls = [e[0] for e in log if e[4].get("type") == "poll"]
    if scenario not in ("slow", "change"): need(all((b - a) * SPEED > 1.9 for a, b in zip(times, times[1:])), "requests too close")
    gaps = [(b - a) * SPEED for a, b in zip(polls, polls[1:])]
    if scenario == "quiet": need(not log, "traffic before the first crew action")
    if scenario == "ok":
        need(all(e[1] == "POST" and "?" not in e[2] for e in log), "POST without a query expected")
        need([e[4]["type"] for e in log[:3]] == ["poll", "cpdlc", "poll"], "order")
        need(log[1][4] == {"logon": CODE, "from": "TEST388", "to": "XXAA", "type": "cpdlc", "packet": "/data2/1//Y/REQUEST LOGON & {A} 100%\nTWO"}, "form")
        need(all(19.5 < g < 40 for g in gaps[:5]), f"fast polls {gaps[:5]}"); slow = gaps[10:]
        need(len(slow) > 2 and all(44.5 < g < 90 for g in slow), f"slow polls {slow}")
    if scenario == "get": need(all(e[1] == "GET" and e[4].get("logon") == CODE for e in log), "GET expected")
    if scenario == "badcode": need(len(log) == 1, f"{len(log)} requests with a bad code")
    if scenario == "inuse": need(len(log) >= 2 and (times[1] - times[0]) * SPEED >= 99, "asked again too early")
    if scenario == "redirect": need(all("stolen" not in e[2] for e in log), "redirect followed")
    if scenario == "ping": need(all(e[4]["type"] == "ping" for e in log) and len(log) == 3, "a ping must not start polling")
    if scenario == "dead": need(len(gaps) >= 5 and all(44.5 < g < 90 for g in gaps[2:]), "three tries for the crew, then the normal interval")
    if scenario == "gone": need(len(gaps) >= 13 and all(44.5 < g < 90 for g in gaps), "the normal interval all the time")
    if scenario == "dns": need("asked for" in r.stdout and not log, "the slow name server was not used")
    if scenario == "tls_refused": need(not log, "a request (and the code) reached a server with a wrong certificate")
    print(f"{'ok  ' if not problems else 'BAD '} {scenario:9} {len(log):3} requests  gaps {[round(g) for g in gaps[:14]]} {problems or ''}")
    if problems: print(r.stdout, r.stderr)
    return not problems
if __name__ == "__main__":
    binary, names = sys.argv[1], sys.argv[2:] or ["quiet", "ok", "get", "badcode", "inuse", "http500", "retry", "slow", "redirect", "garbage", "huge", "ping", "change",
                                                  "half", "drip", "dead", "gone", "off", "again", "echo", "hang", "dns", "tls", "winhttp"]
    here = os.path.dirname(os.path.abspath(__file__))
    with tempfile.TemporaryDirectory() as d, concurrent.futures.ThreadPoolExecutor(4) as pool:         # they wait most of the time
        jobs = [(binary, n) for n in names if n not in ("dns", "tls", "winhttp")]
        if "dns" in names:
            subprocess.run(["clang", "-dynamiclib", "-DSLOW_NAMES", here + "/../../test_acars_net.c", "-o", d + "/names.dylib"], check=True)
            jobs.append((binary, "dns", None, False, d + "/names.dylib"))
        if "tls" in names:
            ours, other = certificate(d, "localhost"), certificate(d, "other.invalid")
            jobs += [(binary, "tls_good", ours, True), (binary, "tls_refused", ours), (binary, "tls_refused", other, True)]      # unknown issuer; known, but for another host
        good = list(pool.map(lambda job: run(*job), jobs))
        if "winhttp" in names:                             # the Windows half with a stand-in for WinHTTP
            open(d + "/windows.h", "w").write(f'#define STAND_IN\n#include "{here}/winhttp.c"\n#undef STAND_IN\n')
            open(d + "/winhttp.h", "w").close()
            subprocess.run(["clang", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-D_WIN32=1", "-DA380X_ACARS_TEST", "-I", d, here + "/winhttp.c", here + "/../../a380x_cpdlc.c", "-lm", "-o", d + "/winhttp"], check=True)
            r = subprocess.run([d + "/winhttp"], capture_output=True, text=True, timeout=120)
            good.append(r.returncode == 0)
            print("ok  " if good[-1] else "BAD ", "winhttp    ", r.stdout.strip())
    print(f"{len(good)} scenarios, {good.count(False)} failed")
    sys.exit(0 if all(good) else 1)
