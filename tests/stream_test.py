import json
import os
import pathlib
import select
import subprocess
import sys
import tempfile


ROOT = pathlib.Path(__file__).resolve().parent


def main():
    executable = pathlib.Path(sys.argv[1]).resolve()
    fingerprint = len(sys.argv) > 2 and sys.argv[2] == "fingerprint"
    server = subprocess.Popen(
        [sys.executable, str(ROOT / "icy_server.py"), "0",
         str(ROOT / "fixtures" / "test.mp3")],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        ready, _, _ = select.select([server.stdout], [], [], 10)
        if not ready:
            raise RuntimeError("ICY server did not start")
        port = int(server.stdout.readline().strip())
        with tempfile.TemporaryDirectory(prefix="streamripper-test-") as temp:
            env = dict(os.environ, HOME=temp, XDG_CONFIG_HOME=temp)
            result = subprocess.run(
                [str(executable), f"http://127.0.0.1:{port}/stream",
                 "-d", temp, "-s", "-c", "-l", "4", "-k", "0",
                 "--xs-none", "--with-id3v1", "-a", "show", "--debug",
                 *(["-o", "fingerprint"] if fingerprint else [])],
                cwd=temp, env=env, capture_output=True, text=True, timeout=30,
            )
            if result.returncode:
                raise AssertionError(f"streamripper2 failed: {result.stderr}")
            tracks = sorted(pathlib.Path(temp).rglob("*.mp3"))
            if not tracks:
                raise AssertionError(f"No MP3 output: {result.stdout} {result.stderr}")
            for track in tracks:
                subprocess.run(
                    ["ffprobe", "-v", "error", "-show_entries",
                     "format=format_name", "-of", "json", str(track)],
                    check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                    text=True, timeout=10,
                )
            cue = pathlib.Path(temp) / "show.cue"
            if not cue.is_file():
                raise AssertionError("Missing cue sheet")
            text = cue.read_text(encoding="utf-8")
            if "König" not in text or "Lied" not in text:
                log = pathlib.Path(temp, "gcs.txt").read_text(errors="replace")
                lines = [line for line in log.splitlines()
                         if "FFmpeg source" in line or "have_track_info" in line
                         or "VERIFIED TRACK" in line]
                raise AssertionError(
                    f"Missing UTF-8 metadata in cue: {text!r}\n"
                    f"stdout: {result.stdout}\nstderr: {result.stderr}\n"
                    f"log: {lines[:30]}"
                )
            tagged = []
            for track in tracks:
                if track.name == "show.mp3":
                    continue
                probe = subprocess.run(
                    ["ffprobe", "-v", "error", "-show_entries", "format_tags",
                     "-of", "json", str(track)],
                    check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                    text=True, timeout=10,
                )
                tags = json.loads(probe.stdout).get("format", {}).get("tags", {})
                if tags.get("artist") == "König" and "Lied" in tags.get("title", ""):
                    tagged.append(track)
            if not tagged:
                raise AssertionError(f"No correctly tagged track found: {tracks}")
    finally:
        server.terminate()
        try:
            server.wait(timeout=5)
        except subprocess.TimeoutExpired:
            server.kill()
            server.wait(timeout=5)


if __name__ == "__main__":
    main()
