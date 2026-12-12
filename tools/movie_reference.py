#!/usr/bin/env python3
"""Reference decode of a PSMF movie for checking a decoder (#196, groundwork for #19).

    python tools/movie_reference.py <movie.pmsf> [--out DIR] [--dumper EXE] [--ffmpeg DIR]

1. `p3p_mpeg_dump` (platform/pc/mpeg_dump.cpp) splits the movie with our
   demultiplexer: video.h264, audio.wav (ATRAC3plus), aus.csv.
2. An external FFmpeg (installed by the user; never vendored, see
   docs/NEXT_STEPS.md) decodes them: video.framemd5 (MD5 of every decoded
   picture, yuv420p), luma.framecrc (adler32 of every picture's Y plane, for
   decoders with another chroma layout such as the New 3DS MVD, #198) and
   reference.wav (S16 stereo PCM).
3. ffprobe demultiplexes the original movie on its own; our video access units
   must have the same sizes, and every PTS we attach must equal ffprobe's.
4. Our ATRAC3plus decode (decoded.wav from p3p_mpeg_dump, #200) is compared
   with reference.wav sample by sample: at most AUDIO_MAX_DIFF apart and an SNR
   of at least AUDIO_MIN_SNR_DB (FFmpeg 7.1.1 runs its IMDCT through av_tx, we
   through a plain FFT, so the last bit may differ).

Writes summary.json next to the outputs and prints the paths. The outputs are
derived from game data: keep them in .tmp/ (the default), never commit them.
Exit codes: 0 ok, 1 mismatch or tool failure, 2 usage, 77 no FFmpeg (skip).
"""
import argparse
import array
import csv
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = ".exe" if os.name == "nt" else ""
AUDIO_MAX_DIFF = 2
AUDIO_MIN_SNR_DB = 90.0


def pcm16(path):
    with wave.open(str(path), "rb") as w:
        samples = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder != "little":
        samples.byteswap()
    return samples


def compare_pcm(ours_path, reference_path):
    ours, ref = pcm16(ours_path), pcm16(reference_path)
    differing = max_diff = 0
    signal = noise = 0
    for a, b in zip(ours, ref):
        d = a - b
        if d:
            differing += 1
            max_diff = max(max_diff, abs(d))
            noise += d * d
        signal += b * b
    snr = 10 * math.log10(signal / noise) if noise else None
    ok = len(ours) == len(ref) and max_diff <= AUDIO_MAX_DIFF and (snr is None or snr >= AUDIO_MIN_SNR_DB)
    return {"samples": len(ours), "reference_samples": len(ref), "differing": differing, "max_abs_diff": max_diff,
            "snr_db": round(snr, 1) if snr is not None else "identical", "max_allowed_diff": AUDIO_MAX_DIFF,
            "min_snr_db": AUDIO_MIN_SNR_DB, "ok": ok}


def find_tool(name, folder):
    if folder:
        for candidate in (Path(folder) / (name + EXE), Path(folder) / "bin" / (name + EXE)):
            if candidate.is_file():
                return str(candidate)
        return None
    return shutil.which(name)


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], capture_output=True, check=False, **kw)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def psmf_stream(movie, scratch):
    """The MPEG-PS part of a PSMF file (after its header), for ffprobe."""
    data = Path(movie).read_bytes()
    if data[:4] != b"PSMF":
        raise SystemExit(f"{movie}: not a PSMF file")
    offset, size = int.from_bytes(data[8:12], "big"), int.from_bytes(data[12:16], "big")
    path = scratch / "stream.mps"
    path.write_bytes(data[offset:offset + size])
    return path


def compare_video(aus, ffprobe, mps):
    out = run([ffprobe, "-v", "error", "-select_streams", "v", "-show_entries", "packet=size,pts", "-of", "csv=p=0", mps], text=True)
    if out.returncode:
        return {"ok": False, "error": out.stderr.strip()}
    theirs = []
    for line in out.stdout.splitlines():
        if line.strip():
            pts, size = line.strip().split(",")[:2]
            theirs.append((int(size), None if pts == "N/A" else int(pts)))
    ours = [(int(r["size"]), int(r["pts"])) for r in aus if r["stream"] == "video"]
    sizes = sum(1 for a, b in zip(ours, theirs) if a[0] == b[0])
    with_pts = [(a, b) for a, b in zip(ours, theirs) if a[1] >= 0]
    pts = sum(1 for a, b in with_pts if a[1] == b[1])
    return {"ok": len(ours) == len(theirs) == sizes and pts == len(with_pts),
            "ours": len(ours), "ffprobe": len(theirs), "same_size": sizes, "our_pts": len(with_pts), "same_pts": pts}


def main():
    a = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    a.add_argument("movie")
    a.add_argument("--out", help="output folder (default .tmp/movie-reference/<movie name>)")
    a.add_argument("--dumper", default=str(ROOT / "build" / ("p3p_mpeg_dump" + EXE)))
    a.add_argument("--ffmpeg", help="folder with ffmpeg and ffprobe (default: PATH, or $P3P_FFMPEG)")
    args = a.parse_args()

    folder = args.ffmpeg or os.environ.get("P3P_FFMPEG")
    ffmpeg, ffprobe = find_tool("ffmpeg", folder), find_tool("ffprobe", folder)
    if not ffmpeg or not ffprobe:
        print("SKIP: no ffmpeg/ffprobe (PATH, --ffmpeg or P3P_FFMPEG)")
        return 77
    if not Path(args.dumper).is_file():
        print(f"no dumper at {args.dumper}: build the p3p_mpeg_dump target", file=sys.stderr)
        return 2
    out = Path(args.out) if args.out else ROOT / ".tmp" / "movie-reference" / Path(args.movie).stem
    out.mkdir(parents=True, exist_ok=True)

    dump = run([args.dumper, args.movie, out], text=True)
    print(dump.stdout, end="")
    if dump.returncode:
        print(dump.stderr, file=sys.stderr, end="")
        return 1
    with open(out / "aus.csv", newline="") as f:
        aus = list(csv.DictReader(f))

    summary = {"movie": Path(args.movie).name, "ffmpeg": run([ffmpeg, "-version"], text=True).stdout.splitlines()[0]}
    ok = True
    md5 = run([ffmpeg, "-v", "error", "-y", "-i", out / "video.h264", "-pix_fmt", "yuv420p", "-f", "framemd5", out / "video.framemd5"], text=True)
    if md5.returncode:
        print(md5.stderr, file=sys.stderr)
        return 1
    luma = run([ffmpeg, "-v", "error", "-y", "-i", out / "video.h264", "-vf", "extractplanes=y", "-f", "framecrc", out / "luma.framecrc"],
               text=True)
    if luma.returncode:
        print(luma.stderr, file=sys.stderr)
        return 1
    frames = sum(1 for line in open(out / "video.framemd5") if line and not line.startswith("#"))
    summary["video"] = {"access_units": sum(1 for r in aus if r["stream"] == "video"), "decoded_frames": frames,
                        "framemd5": "video.framemd5", "framemd5_sha256": sha256(out / "video.framemd5"),
                        "luma_framecrc": "luma.framecrc", "luma_framecrc_sha256": sha256(out / "luma.framecrc")}
    ok &= frames == summary["video"]["access_units"]

    if (out / "audio.wav").is_file():
        # asetpts: the WAV demuxer's byte-rate timestamps repeat; PCM is the same either way.
        pcm = run([ffmpeg, "-v", "error", "-y", "-i", out / "audio.wav", "-af", "asetpts=N/SR/TB", "-c:a", "pcm_s16le",
                   out / "reference.wav"], text=True)
        if pcm.returncode:
            print(pcm.stderr, file=sys.stderr)
            return 1
        aus_audio = [r for r in aus if r["stream"] == "audio"]
        summary["audio"] = {"access_units": len(aus_audio), "reference_wav": "reference.wav",
                            "reference_wav_sha256": sha256(out / "reference.wav")}
        probe = run([ffprobe, "-v", "error", "-show_entries", "stream=duration_ts,sample_rate,channels", "-of", "json",
                     out / "reference.wav"], text=True)
        stream = json.loads(probe.stdout)["streams"][0] if probe.returncode == 0 else {}
        samples = int(stream.get("duration_ts", 0))
        summary["audio"].update({"samples": samples, "sample_rate": int(stream.get("sample_rate", 0)),
                                 "channels": stream.get("channels")})
        ok &= samples == 2048 * len(aus_audio)
        if (out / "decoded.wav").is_file():
            summary["audio"]["decoded_vs_reference"] = compare_pcm(out / "decoded.wav", out / "reference.wav")
            ok &= summary["audio"]["decoded_vs_reference"]["ok"]

    mps = psmf_stream(args.movie, out)
    summary["video_split_vs_ffprobe"] = compare_video(aus, ffprobe, mps)
    mps.unlink()
    ok &= summary["video_split_vs_ffprobe"]["ok"]
    summary["ok"] = bool(ok)

    (out / "summary.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(json.dumps(summary, indent=2))
    print(f"outputs: {out}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
