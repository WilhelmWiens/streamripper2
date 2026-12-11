import http.server
import os
import pathlib
import re
import signal
import subprocess
import sys
import tempfile
import threading
import time

# The CLI reports a failed rip as "error <code> [<message>]" on stderr
ERROR_REPORT = re.compile(r"^error \d+ \[", re.M)


def check_interrupt(executable, home, env, fixture, reconnect=False):
    stop = threading.Event()
    reconnected = threading.Event()
    audio = fixture.read_bytes()
    requests = 0

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            nonlocal requests
            requests += 1
            if requests > 1:
                reconnected.set()
            self.send_response(200)
            self.send_header("Content-Type", "audio/mpeg")
            self.end_headers()
            try:
                if reconnect and requests == 1:
                    for _ in range(30):
                        if stop.is_set():
                            break
                        self.wfile.write(audio)
                        self.wfile.flush()
                        stop.wait(0.05)
                    return
                while not stop.is_set():
                    self.wfile.write(audio)
                    self.wfile.flush()
                    stop.wait(0.05)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def log_message(self, _format, *_args):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever)
    thread.start()
    process = None
    try:
        show_name = "reconnected" if reconnect else "interrupted"
        args = [executable, f"http://127.0.0.1:{server.server_port}/audio.mp3",
                "-d", home, "-s", "-a", show_name, "--quiet"]
        if not reconnect:
            args.append("-c")
        process = subprocess.Popen(
            args,
            cwd=home, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True,
        )
        output = pathlib.Path(home, f"{show_name}.mp3")
        deadline = time.monotonic() + 15
        while (not output.exists() or output.stat().st_size == 0) and \
                process.poll() is None and time.monotonic() < deadline:
            time.sleep(0.05)
        if not output.exists() or output.stat().st_size == 0:
            raise AssertionError("Recording did not start before interrupt")
        if reconnect:
            original_inode = output.stat().st_ino
            if not reconnected.wait(15):
                raise AssertionError("Recording did not reconnect after server disconnect")
            deadline = time.monotonic() + 15
            while process.poll() is None and time.monotonic() < deadline:
                if output.exists():
                    stat = output.stat()
                    if stat.st_ino != original_inode and stat.st_size > 0:
                        break
                time.sleep(0.05)
            else:
                raise AssertionError("Recording did not resume after reconnection")
        process.send_signal(signal.SIGINT)
        stdout, stderr = process.communicate(timeout=15)
        assert process.returncode == 0 and not ERROR_REPORT.search(stderr), (stdout, stderr)
    finally:
        if process and process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        stop.set()
        server.shutdown()
        server.server_close()
        thread.join(timeout=5)


def check_splitpoint_options(run, home, source):
    log = pathlib.Path(home, "gcs.txt")
    cases = [
        ("-1", "-1:-2", 0, 0, 0),
        ("101", "200:200", 102, 200, 200),
        ("100", "30:40", 0, 0, 0),
        ("100", "70:150", 100, 100, 150),
        ("100", "150:70", 100, 150, 100),
    ]
    for silence, window, expected_silence, expected_first, expected_second in cases:
        log.unlink(missing_ok=True)
        result = run(
            str(source), "-A", "-c", "-M", "1", "--quiet", "--debug",
            "--xs2", f"--xs-silence-length={silence}",
            f"--xs-search-window={window}",
        )
        assert result.returncode == 0 and not ERROR_REPORT.search(result.stderr), result.stderr
        trace = log.read_text()
        assert f"xs_silence_length: {expected_silence}\n" in trace
        assert f"xs_search_window: {expected_first},{expected_second}\n" in trace

    for volume, expected_volume in [("-1", 0), ("101", 100)]:
        log.unlink(missing_ok=True)
        result = run(
            str(source), "-A", "-c", "-M", "1", "--quiet", "--debug",
            "--xs2", f"--xs-min-volume={volume}",
        )
        assert result.returncode == 0 and not ERROR_REPORT.search(result.stderr), result.stderr
        assert f"xs_min_volume: {expected_volume}\n" in log.read_text()

    # The documented underscore spelling must behave like the hyphenated one
    log.unlink(missing_ok=True)
    result = run(
        str(source), "-A", "-c", "-M", "1", "--quiet", "--debug",
        "--xs2", "--xs_silence_length=100", "--xs_search_window=70:150",
        "--xs_min_volume=7",
    )
    assert result.returncode == 0 and not ERROR_REPORT.search(result.stderr), result.stderr
    trace = log.read_text()
    assert "xs_silence_length: 100\n" in trace
    assert "xs_search_window: 100,150\n" in trace
    assert "xs_min_volume: 7\n" in trace


def check_index_playlist(executable, home, env, fixture):
    stop = threading.Event()
    requests = []
    audio = fixture.read_bytes()

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append(self.path)
            if self.path == "/":
                body = b'<a href="station.m3u">station</a>'
                content_type = "text/html"
            elif self.path == "/station.m3u":
                body = b"#EXTM3U\naudio.mp3\n"
                content_type = "audio/x-mpegurl"
            elif self.path == "/audio.mp3":
                body = None
                content_type = "audio/mpeg"
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            if body is not None:
                self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                if body is not None:
                    self.wfile.write(body)
                else:
                    while not stop.is_set():
                        self.wfile.write(audio)
                        self.wfile.flush()
                        stop.wait(0.01)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def log_message(self, _format, *_args):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever)
    thread.start()
    try:
        result = subprocess.run(
            [executable, f"http://127.0.0.1:{server.server_port}/",
             "-d", home, "-s", "-c", "-M", "1", "-a", "indexed", "--quiet"],
            cwd=home, env=env, capture_output=True, text=True, timeout=20,
        )
        assert result.returncode == 0 and not ERROR_REPORT.search(result.stderr), result.stderr
        assert {"/", "/station.m3u", "/audio.mp3"}.issubset(requests), requests
        assert pathlib.Path(home, "indexed.mp3").stat().st_size >= 1024 * 1024
        timed = subprocess.run(
            [executable, f"http://127.0.0.1:{server.server_port}/audio.mp3",
             "-d", home, "-s", "-c", "-l", "2", "-a", "timed", "--stderr"],
            cwd=home, env=env, capture_output=True, text=True, timeout=20,
        )
        assert timed.returncode == 0 and not ERROR_REPORT.search(timed.stderr), timed.stderr
        assert "Connecting..." in timed.stderr
        assert "Time to stop is here" in timed.stderr
        assert pathlib.Path(home, "timed.mp3").stat().st_size > 0
    finally:
        stop.set()
        server.shutdown()
        server.server_close()
        thread.join(timeout=5)


def main():
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory(prefix="streamripper-cli-") as home:
        env = dict(os.environ, HOME=home, XDG_CONFIG_HOME=home)

        def run(*args):
            return subprocess.run(
                [executable, *args], cwd=home, env=env,
                capture_output=True, text=True, timeout=10,
            )

        help_result = run("-h")
        assert help_result.returncode == 0
        assert "Usage" in help_result.stdout or "usage" in help_result.stdout.lower()
        no_args = run()
        assert no_args.returncode == 2 and "Usage" in no_args.stdout
        version = run("-v")
        assert version.returncode == 0 and "Streamripper2" in version.stdout
        assert run("--version").returncode == 0
        fingerprint_option = run("http://example.invalid/", "-o", "fingerprint", "-h")
        assert fingerprint_option.returncode == 0, fingerprint_option.stderr
        for option in ("--cleanup-incomplete", "--cleanup-incomplete=12"):
            result = run("http://example.invalid/", option, "-h")
            assert result.returncode == 0, result.stderr

        cases = [
            (["http://example.invalid/", "-f"], "obsolete"),
            (["http://example.invalid/", "-P"], "obsolete"),
            (["http://example.invalid/", "-o", "invalid"], "requires"),
            (["http://example.invalid/", "--unknown-option"], "Usage"),
            (["--quiet", "http://example.invalid/"], "first parameter"),
            (["http://example.invalid/", "--xs-search-window=bad"], "expected num:num"),
            (["http://example.invalid/", "--xs-padding=bad"], "expected num:num"),
            (["http://example.invalid/", "--cleanup-incomplete=0"], "1 to 365000"),
            (["http://example.invalid/", "--cleanup-incomplete=-1"], "1 to 365000"),
            (["http://example.invalid/", "--cleanup-incomplete=12x"], "1 to 365000"),
            (["http://example.invalid/", "--cleanup-incomplete", "12"], "use --cleanup-incomplete="),
        ]
        for args, message in cases:
            result = run(*args)
            assert result.returncode != 0, args
            assert message in result.stderr, (args, result.stderr)

        result = run(
            "http://example.invalid/", "-a", "show", "-A", "-c", "-d", home,
            "-D", "%A-%T", "-i", "-k", "0", "-l", "2", "-m", "1",
            "-M", "2", "-o", "never", "-q", "1", "-s", "-t", "-T",
            "-u", "test-agent", "-w", "rules", "--stderr", "--quiet",
            "--xs2", "--xs-min-volume=1", "--xs-silence-length=100",
            "--xs-search-window=100:100", "--xs-offset=0", "--xs-padding=0:0",
            "--with-id3v1", "--with-id3v2", "--without-id3v1",
            "--without-id3v2", "-h",
        )
        assert result.returncode == 0, result.stderr

        source = pathlib.Path(home, "long.mp3")
        fixture = pathlib.Path(__file__).parent / "fixtures" / "test.mp3"
        subprocess.run(
            ["ffmpeg", "-nostdin", "-v", "error", "-stream_loop", "100",
             "-i", str(fixture), "-c", "copy", str(source)],
            check=True, capture_output=True, timeout=30,
        )
        incomplete = pathlib.Path(home, "incomplete")
        incomplete.mkdir(exist_ok=True)
        old = incomplete / "old.mp3"
        recent = incomplete / "recent.mp3"
        for path, days in ((old, 9), (recent, 7)):
            path.write_bytes(b"partial")
            timestamp = time.time() - days * 86400
            os.utime(path, (timestamp, timestamp))
        result = run(str(source), "-d", home, "-s", "-c", "-M", "1",
                     "--cleanup-incomplete=12", "--quiet")
        assert result.returncode == 0 and old.exists(), result.stderr
        result = run(str(source), "-d", home, "-s", "-c", "-M", "1",
                     "--cleanup-incomplete", "--quiet")
        assert result.returncode == 0 and not old.exists() and recent.exists(), result.stderr
        result = run(str(source), "-d", home, "-s", "-c", "-M", "1",
                     "-a", "recording", "--quiet")
        assert result.returncode == 0 and not ERROR_REPORT.search(result.stderr), result.stderr
        recording = pathlib.Path(home, "recording.mp3")
        assert recording.stat().st_size >= 1024 * 1024
        assert recording.stat().st_size < source.stat().st_size
        subprocess.run(
            ["ffprobe", "-v", "error", "-show_entries", "format=format_name",
             "-of", "default=nw=1", str(recording)],
            check=True, capture_output=True, timeout=10,
        )
        check_splitpoint_options(run, home, source)
        check_index_playlist(executable, home, env, fixture)
        check_interrupt(executable, home, env, fixture)
        check_interrupt(executable, home, env, fixture, reconnect=True)


if __name__ == "__main__":
    main()
