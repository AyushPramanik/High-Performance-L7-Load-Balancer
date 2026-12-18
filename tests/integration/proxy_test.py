#!/usr/bin/env python3
"""Real TCP integration tests; no third-party Python dependencies."""

import concurrent.futures
import http.client
import http.server
import pathlib
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest

BINARY = sys.argv.pop(1)


class Backend(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path == "/slow":
            time.sleep(0.7)
        body = (
            self.path
            + "|"
            + self.headers.get("X-Forwarded-For", "")
            + "|"
            + self.headers.get("X-Remove", "")
        ).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "keep-alive, X-Secret")
        self.send_header("X-Secret", "private")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def do_POST(self):
        # The proxy de-chunks and normalizes the framing.
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_HEAD(self):
        self.send_response(200)
        self.send_header("Content-Length", "123")
        self.end_headers()


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class ProxyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.backend = Server(("127.0.0.1", 0), Backend)
        threading.Thread(target=cls.backend.serve_forever, daemon=True).start()
        cls.port = free_port()
        cls.tmp = tempfile.TemporaryDirectory()
        cls.config = pathlib.Path(cls.tmp.name) / "config.yaml"
        cls.config.write_text(f"""port: {cls.port}
metrics_port: 0
workers: 4
timeout_ms: 300
shutdown_timeout_ms: 1500
body_limit: 1024
backends:
  - {{id: test, address: 127.0.0.1, port: {cls.backend.server_port}}}
""")
        cls.log = open(pathlib.Path(cls.tmp.name) / "proxy.log", "w+")
        cls.proc = subprocess.Popen(
            [BINARY, str(cls.config)], stdout=cls.log, stderr=cls.log
        )
        for _ in range(100):
            if cls.proc.poll() is not None:
                cls.log.seek(0)
                raise RuntimeError(cls.log.read())
            try:
                with socket.create_connection(("127.0.0.1", cls.port), timeout=0.1):
                    break
            except OSError:
                time.sleep(0.03)
        else:
            raise RuntimeError("listener did not start")

    @classmethod
    def tearDownClass(cls):
        cls.proc.send_signal(signal.SIGTERM)
        try:
            cls.proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            cls.proc.kill()
            cls.proc.wait()
            raise
        cls.backend.shutdown()
        cls.log.close()
        cls.tmp.cleanup()
        if cls.proc.returncode != 0:
            raise AssertionError(f"proxy exited {cls.proc.returncode}")

    def connection(self):
        return http.client.HTTPConnection("127.0.0.1", self.port, timeout=3)

    def raw(self, data):
        with socket.create_connection(("127.0.0.1", self.port), timeout=3) as s:
            s.sendall(data)
            out = b""
            while b"\r\n\r\n" not in out:
                chunk = s.recv(4096)
                if not chunk:
                    break
                out += chunk
            return out

    def test_forward_headers_keepalive(self):
        c = self.connection()
        for _ in range(3):
            c.request(
                "GET",
                "/hello?x=1",
                headers={
                    "Connection": "keep-alive, X-Remove",
                    "X-Remove": "secret",
                    "X-Forwarded-For": "spoof",
                },
            )
            r = c.getresponse()
            self.assertEqual(r.status, 200)
            self.assertIsNone(r.getheader("X-Secret"))
            self.assertEqual(r.read(), b"/hello?x=1|127.0.0.1|")
        c.close()

    def test_chunked_request(self):
        c = self.connection()
        c.request("POST", "/echo", body=iter([b"ab", b"cd"]), encode_chunked=True)
        r = c.getresponse()
        self.assertEqual(r.status, 200)
        self.assertEqual(r.read(), b"abcd")
        c.close()

    def test_head_followed_by_get(self):
        c = self.connection()
        c.request("HEAD", "/")
        r = c.getresponse()
        self.assertEqual(r.getheader("Content-Length"), "123")
        self.assertEqual(r.read(), b"")
        c.request("GET", "/next")
        r = c.getresponse()
        self.assertEqual(r.status, 200)
        r.read()
        c.close()

    def test_invalid_and_ambiguous_framing(self):
        for data in [
            b"BOGUS\r\n\r\n",
            b"GET / HTTP/1.1\r\n\r\n",
            b"POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n",
            b"GET / HTTP/1.1\r\nHost: x\r\nConnection: Content-Length\r\n\r\n",
        ]:
            self.assertIn(b"400 Bad Request", self.raw(data))

    def test_limits_and_expect(self):
        self.assertIn(
            b"413 Payload Too Large",
            self.raw(b"POST / HTTP/1.1\r\nHost: x\r\nContent-Length: 1025\r\n\r\n"),
        )
        self.assertIn(
            b"417 Expectation Failed",
            self.raw(
                b"POST / HTTP/1.1\r\nHost: x\r\nExpect: 100-continue\r\nContent-Length: 4\r\n\r\n"
            ),
        )
        self.assertIn(
            b"431 Request Header Fields Too Large",
            self.raw(
                b"GET / HTTP/1.1\r\nHost: x\r\nX-Large: " + b"x" * 17000 + b"\r\n\r\n"
            ),
        )

    def test_timeout(self):
        c = self.connection()
        c.request("GET", "/slow")
        r = c.getresponse()
        self.assertEqual(r.status, 504)
        r.read()
        c.close()

    def test_concurrent_clients(self):
        def one(_):
            c = self.connection()
            c.request("GET", "/parallel")
            r = c.getresponse()
            body = r.read()
            c.close()
            return r.status, body

        with concurrent.futures.ThreadPoolExecutor(max_workers=12) as pool:
            results = list(pool.map(one, range(80)))
        self.assertTrue(
            all(
                status == 200 and body.startswith(b"/parallel|")
                for status, body in results
            )
        )


if __name__ == "__main__":
    unittest.main()
