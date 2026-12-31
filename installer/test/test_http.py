# SPDX-License-Identifier: GPL-3.0-or-later
"""The network layer of the Mac (mac/a3i_mac.c, libcurl) against two servers on this computer: what the mock cannot show. build.sh runs it:
    python3 test_http.py <command line tool that may use http> <the ordinary one>
"""
import hashlib
import http.server
import os
import re
import signal
import subprocess
import sys
import threading
import unittest

HTTPS_ONLY, EXE = (os.path.abspath(sys.argv.pop()) for _ in range(2))
DATA = bytes(range(256)) * 400                                       # 102400 bytes
HUGE = 3 << 30


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *_):
        pass

    def head(self, status, *headers):
        self.send_response(status)
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()

    def part(self):
        first, last = map(int, re.fullmatch(r'bytes=(\d+)-(\d+)', self.headers['Range']).groups())
        return first, last, DATA[first:last + 1]

    def do_GET(self):
        server = self.server
        server.asked.append((self.path, self.headers['Range'], self.headers['User-Agent']))
        what = self.path.split('?')[0]
        if what == '/file':
            self.head(200, ('Content-Length', len(DATA)))
            self.wfile.write(DATA)
        elif what == '/part':
            first, last, data = self.part()
            self.head(206, ('Content-Range', f'bytes {first}-{last}/{len(DATA)}'), ('Content-Length', len(data)))
            self.wfile.write(data)
        elif what == '/moved':                                       # as github.com sends a release file to its store
            self.head(302, ('Location', f'http://127.0.0.1:{server.other.server_port}/part?signature=1&expires=2'), ('Content-Length', 5),
                      ('Content-Range', 'bytes 0-4/5'), ('Retry-After', 9))
            self.wfile.write(b'moved')
        elif what == '/loop':
            self.head(302, ('Location', '/loop'), ('Content-Length', 0))
        elif what == '/whole':                                       # knows no Range: everything, as long as somebody takes it
            self.head(200, ('Content-Length', HUGE))
            server.sent = 0
            try:
                while server.sent < HUGE:
                    self.wfile.write(DATA)
                    server.sent += len(DATA)
            except OSError:
                self.close_connection = True
            server.event.set()
        elif what == '/busy':
            self.head(429, ('Retry-After', 7), ('Content-Length', 4))
            self.wfile.write(b'busy')
        elif what == '/cut':
            first, last, data = self.part()
            self.head(206, ('Content-Range', f'bytes {first}-{last}/{len(DATA)}'), ('Content-Length', len(data)))
            self.wfile.write(data[:700])
            self.close_connection = True
        elif what == '/stall':
            self.head(200, ('Content-Length', len(DATA)))
            self.wfile.write(DATA[:700])
            self.wfile.flush()
            server.event.set()
            self.rfile.read(1)                                       # until the other side hangs up
            self.close_connection = True
        elif what == '/chunks':                                      # a body without its size, and headers behind it
            self.head(200, ('Transfer-Encoding', 'chunked'), ('Trailer', 'Retry-After'))
            self.wfile.write(b'3\r\nabc\r\n0\r\nRetry-After: 99\r\n\r\n')
        else:
            self.head(404, ('Content-Length', 0))


class Case(unittest.TestCase):
    def setUp(self):
        self.github, self.store = (http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler) for _ in range(2))
        for server, other in ((self.github, self.store), (self.store, self.github)):
            server.asked, server.other, server.event, server.daemon_threads = [], other, threading.Event(), True
            threading.Thread(target=server.serve_forever, kwargs={'poll_interval': 0.05}, daemon=True).start()
            self.addCleanup(server.server_close)
            self.addCleanup(server.shutdown)
        self.env = {k: v for k, v in os.environ.items() if not k.lower().endswith('_proxy')}

    def start(self, path, *numbers, exe=EXE):
        address = f'http://127.0.0.1:{self.github.server_port}{path}'
        return subprocess.Popen([exe, '--get', address, *map(str, numbers)], env=self.env, stdout=subprocess.PIPE, text=True)

    def get(self, path, *numbers, **options):
        return self.result(self.start(path, *numbers, **options))

    def result(self, run):
        said = run.communicate(timeout=30)[0]
        m = re.fullmatch(r'result (-?\d+) status (\d+) length (-?\d+) range (-?\d+)-(-?\d+)/(-?\d+) retry (\d+) received (\d+) sha256 (\w+) (.*)\n', said)
        self.assertTrue(m, said)
        keys = 'result', 'status', 'length', 'first', 'last', 'total', 'retry', 'received'
        return dict(zip(keys, map(int, m.groups()[:8]))) | {'sha256': m[9], 'error': m[10]}

    def test_a_whole_file(self):
        r = self.get('/file')
        self.assertEqual((r['result'], r['status'], r['length'], r['received'], r['total']), (0, 200, len(DATA), len(DATA), -1))
        self.assertEqual(r['sha256'], hashlib.sha256(DATA).hexdigest())
        self.assertIsNone(self.github.asked[0][1], 'no Range')
        self.assertRegex(self.github.asked[0][2], r'^A380X-Installer/\d+\.\d+$')

    def test_a_part(self):
        r = self.get('/part', 1000, 91000)
        self.assertEqual(r | {'sha256': ''}, dict(result=0, status=206, length=90000, first=1000, last=90999, total=len(DATA), retry=0, received=90000, sha256='', error=''))
        self.assertEqual(r['sha256'], hashlib.sha256(DATA[1000:91000]).hexdigest())
        self.assertEqual(self.github.asked[0][1], 'bytes=1000-90999')

    def test_a_redirect_to_another_host_keeps_the_range(self):
        r = self.get('/moved', 5, 50005)
        self.assertEqual((r['result'], r['status'], r['first'], r['last'], r['total'], r['received']), (0, 206, 5, 50004, len(DATA), 50000))
        self.assertEqual(r['sha256'], hashlib.sha256(DATA[5:50005]).hexdigest(), 'nothing of the first answer')
        self.assertEqual(r['retry'], 0, 'the head is the one of the last answer')
        self.assertEqual([a[:2] for a in self.github.asked + self.store.asked],
                         [('/moved', 'bytes=5-50004'), ('/part?signature=1&expires=2', 'bytes=5-50004')])

    def test_a_server_without_range_is_refused_before_the_body(self):
        r = self.get('/whole', 1000, 2000)
        self.assertEqual((r['result'], r['status'], r['length'], r['received']), (1, 200, HUGE, 0))
        self.assertTrue(self.github.event.wait(20))
        self.assertLess(self.github.sent, 20_000_000, 'only what the two systems had in their buffers')

    def test_retry_after(self):
        r = self.get('/busy')
        self.assertEqual((r['result'], r['status'], r['retry'], r['received']), (0, 429, 7, 4))
        r = self.get('/busy', 0, 10)
        self.assertEqual((r['result'], r['status'], r['retry'], r['received']), (1, 429, 7, 0))

    def test_a_broken_connection(self):
        r = self.get('/cut', 100, 50000)
        self.assertEqual((r['result'], r['status'], r['received']), (-1, 206, 700))
        self.assertTrue(r['error'])
        self.assertEqual(r['sha256'], hashlib.sha256(DATA[100:800]).hexdigest())

    def test_cancel_while_nothing_comes(self):
        run = self.start('/stall')
        self.assertTrue(self.github.event.wait(20))
        run.send_signal(signal.SIGINT)
        r = self.result(run)                                         # 30 s; a stalled transfer is given up after 60
        self.assertEqual((r['result'], r['status']), (-1, 200))
        self.assertLessEqual(r['received'], 700)

    def test_a_body_without_its_size(self):
        r = self.get('/chunks')
        self.assertEqual((r['result'], r['status'], r['length'], r['retry'], r['received']), (0, 200, -1, 0, 3))

    def test_no_answer(self):
        r = self.get('/loop')
        self.assertEqual((r['result'], len(self.github.asked)), (-1, 9), 'the first address and eight more')
        self.github.shutdown()
        self.github.server_close()
        r = self.get('/file')
        self.assertEqual((r['result'], r['status']), (-1, 0))
        self.assertTrue(r['error'])

    def test_the_real_installer_uses_https_only(self):
        self.assertEqual(self.get('/file', exe=HTTPS_ONLY)['result'], -1)
        self.assertEqual(self.github.asked, [])


if __name__ == '__main__':
    unittest.main()
