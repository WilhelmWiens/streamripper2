import http.server
import pathlib
import sys
import time
import time


class AudioHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        audio = pathlib.Path(sys.argv[2]).read_bytes()
        if self.path == "/":
            body = b'<html><a href="/stream.m3u">playlist</a></html>'
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if self.path == "/stream.m3u":
            body = f"http://127.0.0.1:{self.server.server_port}/stream\n".encode()
            self.send_response(200)
            self.send_header("Content-Type", "audio/x-mpegurl")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(200)
        self.send_header("Content-Type", "audio/mpeg")
        self.send_header("Connection", "close")
        self.end_headers()
        try:
            for _repeat in range(1000):
                self.wfile.write(audio)
                self.wfile.flush()
                time.sleep(0.01)
                time.sleep(0.01)
        except (BrokenPipeError, ConnectionResetError):
            pass
        self.server.stream_done = True

    def log_message(self, _format, *_args):
        pass


server = http.server.HTTPServer(("127.0.0.1", int(sys.argv[1])), AudioHandler)
server.stream_done = False
while not server.stream_done:
    server.handle_request()
server.server_close()
