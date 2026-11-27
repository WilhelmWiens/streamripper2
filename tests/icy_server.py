import http.server
import pathlib
import sys
import time


class IcyHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        audio = pathlib.Path(sys.argv[2]).read_bytes()
        if audio.startswith(b"ID3") and len(audio) >= 10:
            tag_size = 10 + sum(
                (audio[index] & 0x7f) << shift
                for index, shift in zip(range(6, 10), (21, 14, 7, 0))
            )
            audio = audio[tag_size:]
        interval = 8192
        self.send_response_only(200, "OK")
        self.send_header("Content-Type", "audio/mpeg")
        self.send_header("Icy-MetaInt", str(interval))
        self.send_header("Icy-Name", "FFmpeg test stream")
        self.send_header("Connection", "close")
        self.end_headers()

        titles = ("König - Erstes Lied", "König - Zweites Lied",
                  "König - Drittes Lied")
        stream_audio = audio * 500
        index = 0
        try:
            for offset in range(0, len(stream_audio), interval):
                chunk = stream_audio[offset:offset + interval]
                self.wfile.write(chunk)
                title = titles[min(index // 40, len(titles) - 1)]
                metadata = f"StreamTitle='{title}';".encode()
                blocks = (len(metadata) + 15) // 16
                self.wfile.write(bytes((blocks,)))
                self.wfile.write(metadata.ljust(blocks * 16, b"\0"))
                self.wfile.flush()
                index += 1
                time.sleep(0.002)
        except (BrokenPipeError, ConnectionResetError):
            pass
        self.close_connection = True

    def log_message(self, _format, *_args):
        pass


server = http.server.HTTPServer((sys.argv[3] if len(sys.argv) > 3 else "127.0.0.1",
                                 int(sys.argv[1])), IcyHandler)
print(server.server_port, flush=True)
server.handle_request()
server.handle_request()
server.server_close()
