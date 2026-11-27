import os
import pathlib
import subprocess
import sys
import tempfile


ROOT = pathlib.Path(__file__).resolve().parent


def main():
    executable = str(pathlib.Path(sys.argv[1]).resolve())
    for media in ("mp3", "aac", "ogg"):
        with tempfile.TemporaryDirectory(prefix="streamripper-format-") as temp:
            result = subprocess.run(
                [executable, str(ROOT / "fixtures" / f"test.{media}"),
                 "-d", temp, "-c", "-a", "show", "-A"],
                cwd=temp, env=dict(os.environ, HOME=temp, XDG_CONFIG_HOME=temp),
                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                timeout=30,
            )
            if result.returncode:
                raise AssertionError(f"{media}: {result.stderr}")
            subprocess.run(
                ["ffprobe", "-v", "error", "-show_entries", "format=format_name",
                 "-of", "default=nw=1", str(pathlib.Path(temp, f"show.{media}"))],
                check=True, stdout=subprocess.DEVNULL, timeout=10,
            )


if __name__ == "__main__":
    main()
