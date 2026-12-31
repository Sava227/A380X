"""A scripted ATC unit behind the fake Hoppie server: checks every packet of a small flight."""
import http.server, os, subprocess, sys, threading, urllib.parse
got, box, fault = [], {}, []
def put(to, frm, text): box.setdefault(to, []).append("{%s cpdlc {%s}}" % (frm, text))
def station(q):
    frm, to, p = q["from"], q["to"], q["packet"]; got.append((to, q["type"], p))
    if p.startswith("REQUEST PREDEP CLEARANCE"):
        put(frm, to, "/data2/55//NE/FSM 1455 010126 XXAA RCD RECEIVED @REQUEST BEING PROCESSED @STANDBY")
        put(frm, to, "/data2/56//WU/CLD 1455 010126 XXAA PDC 018 TEST388 CLRD TO @XXBB@ OFF @26R@ VIA @ABCD1N@ SQUAWK @2547@")
    elif p.endswith("//Y/REQUEST LOGON"): put(frm, to, "/data2/446/%s/NE/LOGON ACCEPTED" % p.split("/")[2])
    elif "REQUEST DIRECT TO ABCDE" in p: put(frm, to, "/data2/447/%s/WU/PROCEED DIRECT TO @ABCDE@" % p.split("/")[2])
    elif p.endswith("/447/N/WILCO"): put(frm, to, "/data2/448//NE/HANDOVER @XXCC@")
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_POST(self):
        q = dict(urllib.parse.parse_qsl(self.rfile.read(int(self.headers["Content-Length"])).decode(), keep_blank_values=True))
        if q["type"] == "poll": body = "ok " + " ".join(box.pop(q["from"], []))
        else: station(q); body = "ok"
        self.send_response(200); self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body.encode())
s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H); threading.Thread(target=s.serve_forever, daemon=True).start()
r = subprocess.run([sys.argv[1]], env={**os.environ, "A380X_ACARS_TEST_URL": f"http://127.0.0.1:{s.server_port}", "A380X_ACARS_TEST_SPEED": "200", "FAKE_CODE": "Fake.Code"}, capture_output=True, text=True, timeout=60)
want = [("XXAA", "telex", "REQUEST PREDEP CLEARANCE \nTEST388 A388 TO XXBB \nAT XXAA STAND B12 \nATIS N"), ("XXAA", "cpdlc", "/data2/1/56/N/WILCO"),
        ("XXBB", "cpdlc", "/data2/2//Y/REQUEST LOGON"), ("XXBB", "cpdlc", "/data2/3//Y/REQUEST DIRECT TO ABCDE"), ("XXBB", "cpdlc", "/data2/4/447/N/WILCO"),
        ("XXBB", "cpdlc", "/data2/5//N/LOGOFF"), ("XXCC", "cpdlc", "/data2/6//Y/REQUEST LOGON"), ("XXCC", "cpdlc", "/data2/7//N/LOGOFF")]
print(r.stdout.strip(), r.stderr[:2000]); print("packets as expected" if got == want else "DIFFERENT:\n" + "\n".join(map(repr, got)))
sys.exit(0 if r.returncode == 0 and got == want else 1)
