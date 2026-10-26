"""THE LAUNCHER TEST SERVER (tools/launcher-test.bat): a local stand-in for voxelbit.net/update/ -- /manifest.json and /manifest.sig from release-update/, /chunks/... from
release-update/store/chunks/. Threaded, keep-alive, 127.0.0.1 only."""
import http.server
import os
import socketserver
import sys
import threading

ROOT = 'C:/voxelbit/release-update'
count = {'n': 0, 'bytes': 0}
lock = threading.Lock()


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def do_GET(self):
        path = self.path.split('?')[0].lstrip('/')
        if path in ('manifest.json', 'manifest.sig'):
            fp = os.path.join(ROOT, path)
        elif path.startswith('chunks/'):
            fp = os.path.join(ROOT, 'store', path)
        else:
            fp = None
        if not fp or not os.path.isfile(fp):
            self.send_response(404)
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        data = open(fp, 'rb').read()
        self.send_response(200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)
        with lock:
            count['n'] += 1
            count['bytes'] += len(data)

    def log_message(self, *a):
        pass


class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


if __name__ == '__main__':
    # (the port read HERE, not on import: tools/launcher_test.pyw imports this with its own arguments -- its
    # --new-customer was read as the port and the buy test died before it started anything)
    PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8765
    srv = S(('127.0.0.1', PORT), H)
    srv.serve_forever()
