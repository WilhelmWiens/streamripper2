import pathlib
import subprocess
import sys
import tempfile


def ffmpeg(*args):
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", *map(str, args)],
                   check=True, timeout=60, capture_output=True)


def main():
    test = pathlib.Path(sys.argv[1]).resolve()
    muxers = subprocess.run(["ffmpeg", "-hide_banner", "-muxers"],
                            check=True, capture_output=True, text=True, timeout=30)
    if not any("chromaprint" in line.split() for line in muxers.stdout.splitlines()):
        print("Skipping fingerprint matching tests: FFmpeg lacks Chromaprint support")
        return
    with tempfile.TemporaryDirectory(prefix="streamripper-fingerprint-audio-") as directory:
        root = pathlib.Path(directory)
        original = root / "original.mp3"
        encoded = root / "encoded.aac"
        shifted = root / "shifted.mp3"
        different = root / "different.mp3"
        shorter = root / "short.mp3"
        silence = root / "silence.mp3"
        melody = "220+110*floor(mod(t/0.8\\,8))"
        other = "330+55*floor(mod(t/1.1\\,7))"
        source = f"aevalsrc=0.25*sin(2*PI*({melody})*t)+0.1*sin(2*PI*({other})*t):s=44100:d=45"
        variation = f"aevalsrc=0.2*sin(2*PI*({melody})*t)+0.2*sin(4*PI*({melody})*t):s=44100:d=45"
        ffmpeg("-f", "lavfi", "-i", source, "-c:a", "libmp3lame", original)
        ffmpeg("-i", original, "-metadata", "title=Another name", "-c:a", "aac",
               "-b:a", "96k", encoded)
        ffmpeg("-ss", "1", "-i", original, "-c:a", "libmp3lame", shifted)
        ffmpeg("-f", "lavfi", "-i", variation, "-c:a", "libmp3lame", different)
        ffmpeg("-t", "20", "-i", original, "-c", "copy", shorter)
        ffmpeg("-f", "lavfi", "-i", "anullsrc=r=44100:cl=mono", "-t", "45",
               "-c:a", "libmp3lame", silence)
        subprocess.run([test, original, encoded, shifted, different, shorter, silence],
                       check=True, timeout=120)


if __name__ == "__main__":
    main()
