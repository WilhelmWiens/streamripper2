import base64
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request


ROOT = pathlib.Path(__file__).resolve().parent
PASSWORD = "streamripper-test"


def command(*args, **kwargs):
    return subprocess.run(args, check=True, text=True, timeout=60, **kwargs)


def podman(*args, **kwargs):
    return command("podman", *args, **kwargs)


def wait_for(predicate, description, timeout=20):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.1)
    raise RuntimeError(f"Timed out waiting for {description}")


def start_container(image, *args):
    result = podman(
        "run", "-d", "--rm", "-p", "127.0.0.1::8000",
        image, *args, capture_output=True,
    )
    container = result.stdout.strip()
    try:
        mapping = podman("port", container, "8000/tcp", capture_output=True)
        port = int(mapping.stdout.strip().rsplit(":", 1)[1])
        wait_for(
            lambda: podman("inspect", "-f", "{{.State.Running}}", container,
                           capture_output=True).stdout.strip() == "true",
            "container to start",
        )
        return container, port
    except Exception:
        subprocess.run(["podman", "rm", "-f", container], check=False, timeout=20)
        raise


def stop_container(container):
    exists = subprocess.run(["podman", "container", "exists", container],
                            check=False, timeout=20)
    if exists.returncode == 0:
        subprocess.run(["podman", "rm", "-f", container], check=True,
                       stdout=subprocess.DEVNULL, timeout=20)
    elif exists.returncode != 1:
        raise RuntimeError(f"Could not inspect container {container}")


def http_ready(url, contains=None):
    try:
        with urllib.request.urlopen(url, timeout=1) as response:
            data = response.read()
            return response.status == 200 and (contains is None or contains in data)
    except (OSError, urllib.error.URLError):
        return False


def set_title(port, title):
    query = urllib.parse.urlencode(
        {"mount": "/live.mp3", "mode": "updinfo", "song": title}
    )
    auth = base64.b64encode(f"admin:{PASSWORD}".encode()).decode()
    request = urllib.request.Request(
        f"http://127.0.0.1:{port}/admin/metadata?{query}",
        headers={"Authorization": f"Basic {auth}"},
    )
    with urllib.request.urlopen(request, timeout=5) as response:
        if response.status != 200:
            raise RuntimeError(f"Icecast metadata update failed: {response.status}")


def check_recording(directory, artist, expected_titles):
    cue = pathlib.Path(directory, "show.cue")
    text = cue.read_text(encoding="utf-8")
    for title in expected_titles:
        if title not in text:
            raise AssertionError(f"Missing {title!r} in cue sheet: {text!r}")

    found = set()
    for path in pathlib.Path(directory).rglob("*.mp3"):
        if path.name == "show.mp3":
            continue
        probe = command(
            "ffprobe", "-v", "error", "-show_entries", "format=format_name:format_tags",
            "-of", "json", str(path), capture_output=True,
        )
        fmt = json.loads(probe.stdout)["format"]
        tags = fmt.get("tags", {})
        data = path.read_bytes()
        if tags.get("artist") != artist or tags.get("title") not in expected_titles:
            continue
        if fmt["format_name"] != "mp3" or not data.startswith(b"ID3\x03"):
            raise AssertionError(f"Invalid MP3 or ID3v2.3 tag: {path}")
        if data[-128:-125] != b"TAG":
            raise AssertionError(f"Missing ID3v1 footer: {path}")
        title = data[-125:-95].rstrip(b"\0").decode("latin-1")
        author = data[-95:-65].rstrip(b"\0").decode("latin-1")
        if title != tags["title"] or author != artist:
            raise AssertionError(f"ID3v1 metadata mismatch: {path}")
        found.add(title)
    if not found:
        raise AssertionError("No completed track with matching ID3v1 and ID3v2 metadata")


def client_args(executable, url, output, duration):
    return [
        executable, url, "-d", output, "-s", "-c", "-l", str(duration),
        "-k", "0", "--xs-none", "--with-id3v1", "-a", "show",
    ]


def check_client(result):
    if result.returncode or re.search(r"^error \d+ \[", result.stderr, re.M):
        raise AssertionError(f"streamripper2 failed: {result.returncode}\n{result.stderr}")


def controlled_test(image, executable, output):
    container, port = start_container(
        image, "python3", "/test/icy_server.py", "8000", "/test/test.mp3", "0.0.0.0"
    )
    try:
        wait_for(lambda: "8000" in podman("logs", container, capture_output=True).stdout,
                 "ICY server readiness")
        args = client_args(executable, f"http://127.0.0.1:{port}/stream", output, 2)
        args.remove("--xs-none")
        args.extend(("--xs2", "--xs-search-window=300:300",
                     "--xs-silence-length=100"))
        result = command(
            *args,
            cwd=output, env=dict(os.environ, HOME=output, XDG_CONFIG_HOME=output),
            capture_output=True,
        )
        check_client(result)
        check_recording(output, "König", ["Erstes Lied", "Zweites Lied"])
    finally:
        stop_container(container)


def icecast_test(image, executable, output):
    container, port = start_container(
        image, "su", "-s", "/bin/sh", "icecast2", "-c",
        "icecast2 -c /etc/icecast2/streamripper2-test.xml",
    )
    source = None
    client = None
    try:
        status = f"http://127.0.0.1:{port}/status-json.xsl"
        wait_for(lambda: http_ready(status), "Icecast readiness")
        source = subprocess.Popen(
            ["ffmpeg", "-nostdin", "-loglevel", "error", "-re", "-stream_loop", "-1",
             "-i", str(ROOT / "fixtures" / "test.mp3"), "-c:a", "copy", "-f", "mp3",
             f"icecast://source:{PASSWORD}@127.0.0.1:{port}/live.mp3"],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
        )
        wait_for(lambda: http_ready(status, b"/live.mp3"), "Icecast source")
        set_title(port, "König - Erstes Lied")
        client = subprocess.Popen(
            client_args(executable, f"http://127.0.0.1:{port}/live.mp3", output, 8),
            cwd=output, env=dict(os.environ, HOME=output, XDG_CONFIG_HOME=output),
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
        )
        time.sleep(2)
        set_title(port, "König - Zweites Lied")
        time.sleep(2)
        set_title(port, "König - Drittes Lied")
        _, stderr = client.communicate(timeout=20)
        check_client(subprocess.CompletedProcess(client.args, client.returncode, "", stderr))
        check_recording(output, "König", ["Erstes Lied", "Zweites Lied"])
    finally:
        for process in (client, source):
            if process and process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)
        stop_container(container)


def main():
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    image = f"localhost/streamripper2-e2e:{os.getpid()}"
    if subprocess.run(["podman", "image", "exists", image], check=False).returncode == 0:
        raise RuntimeError(f"Refusing to overwrite existing image {image}")
    try:
        podman("build", "-t", image, "-f", str(ROOT / "Containerfile"), str(ROOT))
        with tempfile.TemporaryDirectory(prefix="streamripper-podman-") as temp:
            controlled = pathlib.Path(temp, "controlled")
            icecast = pathlib.Path(temp, "icecast")
            controlled.mkdir()
            icecast.mkdir()
            failures = []
            for name, test, output in (
                ("controlled ICY", controlled_test, controlled),
                ("Icecast", icecast_test, icecast),
            ):
                try:
                    test(image, executable, str(output))
                except (AssertionError, OSError, RuntimeError,
                        subprocess.SubprocessError, ValueError) as error:
                    failures.append(f"{name}: {error}")
            if failures:
                raise RuntimeError("\n".join(failures))
    finally:
        if subprocess.run(["podman", "image", "exists", image], check=False).returncode == 0:
            podman("rmi", image, stdout=subprocess.DEVNULL)


if __name__ == "__main__":
    main()
