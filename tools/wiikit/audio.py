# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Audio checks: exact and tolerant comparison of WAVs, speed ratio and offset of a capture,
tone finding, and the steps that put audio in a run record (docs/instruments-audio.md).

Moved into the kit from Wii64/scripts/audio_capture_compare.py and audio_tempo.py (same
author). The exact comparison and the level figures come from WiiStation's
scripts/wav_compare.py, and the tone finder from nintendont's .dev/bench/tone.py (same author).

Standard library only: no numpy. The one thing that needs ffmpeg is decoding or resampling a
file that is not a 16-bit WAV (a FLAC baseline, a capture at another rate); `ffmpeg_for` finds
it through wii_paths and raises NeedsFfmpeg when there is none, which a step reports as SKIP.

Sample counts are frames (one sample per channel); levels are dBFS (0 = a full-scale sine's
peak is 32768) and are floored at -140 so they stay valid JSON.

The library part (read_wav, compare_exact, compare_tolerant, find_tempo, find_tone) has no
dependency on the rest of wiikit; the steps at the bottom register with it.
"""
import array
import math
import os
import pathlib
import subprocess
import sys
import tempfile
import wave
from operator import mul, sub

from .registry import Abort, NotSupported, StepFailed, comparison, step

FLOOR_DB = -140.0
DEFAULT_TOLERANCE = 64.0     # RMS difference in 16-bit steps: about -54 dBFS, below anything audible


class NeedsFfmpeg(Exception):
    """A file needed ffmpeg and there is none (set FFMPEG, or put ffmpeg on PATH)."""


def dbfs(x):
    """X (a 16-bit amplitude) in dB below full scale, floored at -140."""
    return FLOOR_DB if x <= 0 else max(FLOOR_DB, 20.0 * math.log10(x / 32768.0))


# ---- reading ----------------------------------------------------------------------------------
class Wav:
    """One 16-bit PCM file: channels, rate, interleaved samples (an array of 'h')."""

    def __init__(self, path, channels, rate, samples, truncated=False):
        self.path, self.channels, self.rate, self.samples = str(path), channels, rate, samples
        self.truncated = truncated            # the header claimed more frames than the file holds

    @property
    def frames(self):
        return len(self.samples) // self.channels

    @property
    def seconds(self):
        return self.frames / self.rate if self.rate else 0.0

    def mono(self):
        """One value per frame: the mean of the channels, as a list of floats."""
        s, ch = self.samples, self.channels
        if ch == 1:
            return [float(v) for v in s]
        return [v / ch for v in map(sum, zip(*[s[c::ch] for c in range(ch)]))]

    def channel(self, c):
        return [float(v) for v in self.samples[c::self.channels]]

    def first_active(self):
        """The first frame with a non-zero sample, or None for silence."""
        s, ch = self.samples, self.channels
        for start in range(0, len(s), 4096):
            if any(s[start:start + 4096]):
                for i in range(start, min(len(s), start + 4096)):
                    if s[i]:
                        return i // ch
        return None

    def last_active(self):
        s, ch = self.samples, self.channels
        for i in range(len(s) - 1, -1, -1):
            if s[i]:
                return i // ch
        return None

    def info(self):
        return f"{self.channels}ch {self.rate} Hz {self.frames} frames ({self.seconds:.2f} s)"


def read_wav(path):
    """A 16-bit PCM WAV, or anything else ffmpeg can decode (FLAC baselines): a Wav.

    Dolphin writes a WAV's header when it opens the file and corrects the sizes only on a clean
    shutdown (Source/Core/AudioCommon/WaveFile.cpp), so a run that was killed leaves a header
    that claims more frames than the file holds. The bytes present are what is read, and
    `truncated` says the header was wrong."""
    path = pathlib.Path(path)
    if path.suffix.lower() != ".wav":
        tmp = decode(path)
        try:
            return _read(tmp, shown=path)
        finally:
            tmp.unlink(missing_ok=True)
    return _read(path)


def _read(path, shown=None):
    with wave.open(str(path), "rb") as w:
        if w.getcomptype() != "NONE" or w.getsampwidth() != 2:
            raise ValueError(f"{shown or path}: expected uncompressed 16-bit PCM")
        ch, rate, claimed = w.getnchannels(), w.getframerate(), w.getnframes()
        raw = w.readframes(claimed)
    samples = array.array("h")
    samples.frombytes(raw[:len(raw) - len(raw) % (2 * ch)])
    if sys.byteorder == "big":
        samples.byteswap()
    return Wav(shown or path, ch, rate, samples, truncated=len(samples) // ch < claimed)


def ffmpeg_for():
    """The ffmpeg executable (wii_paths.ffmpeg: $FFMPEG, else PATH); NeedsFfmpeg when none."""
    here = str(pathlib.Path(__file__).resolve().parents[1])
    if here not in sys.path:
        sys.path.insert(0, here)
    import wii_paths
    try:
        return str(wii_paths.ffmpeg())
    except wii_paths.NotFound as e:
        raise NeedsFfmpeg(str(e))


def decode(path, rate=None, channels=None):
    """PATH as a temporary 16-bit WAV (optionally resampled to RATE, mixed to CHANNELS);
    the caller deletes it. Needs ffmpeg."""
    ff = ffmpeg_for()
    fd, out = tempfile.mkstemp(suffix=".wav")
    os.close(fd)
    cmd = [ff, "-y", "-loglevel", "error", "-i", str(path), "-c:a", "pcm_s16le"]
    if rate:
        cmd += ["-ar", str(rate)]
    if channels:
        cmd += ["-ac", str(channels)]
    r = subprocess.run(cmd + [out], capture_output=True, text=True)
    if r.returncode != 0:
        pathlib.Path(out).unlink(missing_ok=True)
        raise ValueError(f"ffmpeg could not decode {path}: {r.stderr.strip()[:200]}")
    return pathlib.Path(out)


def _same_format(a, b):
    if (a.channels, a.rate) != (b.channels, b.rate):
        raise ValueError(f"the WAVs differ in format: {a.channels}ch {a.rate} Hz against "
                         f"{b.channels}ch {b.rate} Hz (decode() resamples one with ffmpeg)")


# ---- statistics -------------------------------------------------------------------------------
def stats(w, window_ms=100, silence_floor=64):
    """Peak and RMS in dBFS, clipped samples, the share of silent windows and the longest
    silence: whether anything came out at all, and whether it dropped out in the middle."""
    s = w.samples
    peak = max(map(abs, s), default=0)
    rms = math.sqrt(sum(map(mul, s, s)) / len(s)) if len(s) else 0.0
    step_n = max(1, w.rate * w.channels * window_ms // 1000)
    silent = run = longest = windows = 0
    for i in range(0, len(s), step_n):
        windows += 1
        if max(map(abs, s[i:i + step_n]), default=0) < silence_floor:
            silent += 1
            run += 1
            longest = max(longest, run)
        else:
            run = 0
    return {"seconds": round(w.seconds, 3), "peak_db": round(dbfs(peak), 1), "rms_db": round(dbfs(rms), 1),
            "clipped": sum(1 for v in s if v >= 32767 or v <= -32768),
            "silent_fraction": round(silent / windows, 3) if windows else 1.0,
            "longest_silence_ms": longest * window_ms}


# ---- exact ------------------------------------------------------------------------------------
def compare_exact(a, b):
    """Are A and B the same samples? A dict: identical, and when not, the first differing
    frame, how many samples differ and the largest difference.

    Two dumps are bit-identical only when nothing between the guest and the file depends on the
    host: with Dolphin's audio dump (taken before the mixer resamples, Mixer.cpp
    PushSamples), a run of the same build and input gives the same samples; an emulator
    whose output stage steers by wall time (WiiStation's rate control) does not. When they
    differ, `first_diff_frame` says where."""
    out = {"identical": False, "frames_a": a.frames, "frames_b": b.frames, "compared": 0,
           "first_diff_frame": None, "first_diff_s": None, "differing": 0, "max_diff": 0,
           "format_a": [a.channels, a.rate], "format_b": [b.channels, b.rate]}
    if (a.channels, a.rate) != (b.channels, b.rate):
        out["reason"] = "different formats"
        return out
    xa, xb, ch = a.samples, b.samples, a.channels
    n = min(len(xa), len(xb))
    out["compared"] = n // ch
    if xa[:n] == xb[:n]:
        out["identical"] = len(xa) == len(xb)
        out["reason"] = "identical" if out["identical"] else "identical over the overlap; lengths differ"
        return out
    chunk = 1 << 14
    for i in range(0, n, chunk):
        if xa[i:i + chunk] != xb[i:i + chunk]:
            for j in range(i, min(n, i + chunk)):
                if xa[j] != xb[j]:
                    out["first_diff_frame"] = j // ch
                    out["first_diff_s"] = round(j // ch / a.rate, 4)
                    break
            break
    d = [abs(x - y) for x, y in zip(xa[:n], xb[:n])]
    out["differing"] = sum(1 for v in d if v)
    out["max_diff"] = max(d)
    out["reason"] = (f"first difference at frame {out['first_diff_frame']} ({out['first_diff_s']} s); "
                     f"{out['differing']} samples differ, largest by {out['max_diff']}")
    return out


# ---- tolerant ---------------------------------------------------------------------------------
def find_lag(a, b, max_lag_ms=100, window_frames=1024, start=None):
    """How many frames later B holds what A holds: the lag L that makes b[i + L] match a[i],
    searched within +-MAX_LAG_MS by least squares over WINDOW_FRAMES frames from A's first sound
    (or START). Ties choose the earliest lag. 0 when either file is silent."""
    _same_format(a, b)
    ch = a.channels
    if start is None:
        start = a.first_active()
    if start is None or b.first_active() is None:
        return 0
    w = min(window_frames, a.frames - start)
    if w <= 0:
        return 0
    limit = a.rate * max_lag_ms // 1000
    lo, hi = max(-limit, -start), min(limit, b.frames - w - start)
    if lo > hi:
        raise ValueError("the second WAV is too short for the lag search at this start")
    xa = a.samples[start * ch:(start + w) * ch]
    ea = sum(map(mul, xa, xa))
    # b's energy under the window at each lag, by sliding one frame at a time
    region = b.samples[(start + lo) * ch:(start + hi + w) * ch]
    fe = [sum(v * v for v in region[i:i + ch]) for i in range(0, len(region), ch)]
    eb = sum(fe[:w])
    best, best_lag = None, 0
    for k, lag in enumerate(range(lo, hi + 1)):
        if k:
            eb += fe[k + w - 1] - fe[k - 1]
        seg = region[k * ch:(k + w) * ch]
        err = ea - 2 * sum(map(mul, xa, seg)) + eb
        if best is None or err < best:
            best, best_lag = err, lag
    return best_lag


def compare_tolerant(a, b, max_lag_ms=100, lag_frames=None, start_s=None, duration_s=None,
                     window_frames=1024):
    """RMS and peak difference of B against A after aligning B by cross-correlation within
    +-MAX_LAG_MS (or at LAG_FRAMES, skipping the search). Compares the whole overlap, or
    DURATION_S from START_S (seconds into A; default the first sound). Differences are in
    16-bit steps; `correlation` is 1.0 for the same waveform. Not a rating of how it sounds."""
    _same_format(a, b)
    ch = a.channels
    first = a.first_active()
    if first is None or b.first_active() is None:
        silent = first is None and b.first_active() is None
        if silent:
            return {"lag_frames": 0, "lag_ms": 0.0, "frames": 0, "rms": 0.0, "peak": 0,
                    "rms_db": FLOOR_DB, "correlation": None, "note": "both silent"}
        raise ValueError("one WAV is silent and the other is not")
    lag = lag_frames if lag_frames is not None else find_lag(
        a, b, max_lag_ms, window_frames, None if start_s is None else int(start_s * a.rate))
    i0, i1 = max(0, -lag), min(a.frames, b.frames - lag)
    if start_s is not None or duration_s is not None:
        s0 = int((start_s if start_s is not None else first / a.rate) * a.rate)
        i0 = max(i0, s0)
        if duration_s is not None:
            i1 = min(i1, s0 + int(duration_s * a.rate))
    if i1 <= i0:
        raise ValueError("nothing overlaps at that lag or interval")
    xa = a.samples[i0 * ch:i1 * ch]
    xb = b.samples[(i0 + lag) * ch:(i1 + lag) * ch]
    d = list(map(sub, xa, xb))
    power = sum(map(mul, d, d))
    pa, pb, cross = sum(map(mul, xa, xa)), sum(map(mul, xb, xb)), sum(map(mul, xa, xb))
    rms = math.sqrt(power / len(d))
    return {"lag_frames": lag, "lag_ms": round(lag * 1000 / a.rate, 3), "frames": i1 - i0,
            "rms": round(rms, 3), "peak": max(map(abs, d)), "rms_db": round(dbfs(rms), 1),
            "correlation": round(cross / math.sqrt(pa * pb), 6) if pa and pb else None}


def within(result, tolerance=DEFAULT_TOLERANCE, peak_tolerance=None):
    """Does a compare_tolerant result meet the tolerances (RMS, and optionally peak)?"""
    return result["rms"] <= tolerance and (peak_tolerance is None or result["peak"] <= peak_tolerance)


# ---- speed ratio and offset -------------------------------------------------------------------
def envelope(w, fps=25, smooth_s=1.0):
    """The onset envelope of W at FPS values a second, and the rate it really has: the
    positive change of log energy per block (rhythm and attacks), minus its running mean so
    slow loudness changes do not count. Energy, not spectrum: it finds the pulse of music or
    clicks, and cannot tell two notes of the same loudness apart."""
    x = w.mono()
    hop = max(1, round(w.rate / fps))
    n = len(x) // hop
    le = [math.log1p(math.sqrt(sum(map(mul, blk, blk)) / hop))
          for blk in (x[i * hop:(i + 1) * hop] for i in range(n))]
    flux = [0.0] + [max(0.0, le[i] - le[i - 1]) for i in range(1, n)]
    k = max(1, int(smooth_s * w.rate / hop))
    pre = [0.0]
    for v in flux:
        pre.append(pre[-1] + v)
    out = []
    for i, v in enumerate(flux):
        a, b = max(0, i - k // 2), min(n, i + k // 2 + 1)
        out.append(max(0.0, v - (pre[b] - pre[a]) / (b - a)))
    return out, w.rate / hop


def _stretch(env, factor):
    """ENV lengthened by FACTOR (>1 longer), linear interpolation."""
    n = len(env)
    out = []
    for j in range(int((n - 1) * factor) + 1):
        p = j / factor
        i = int(p)
        out.append(env[i] + (env[min(i + 1, n - 1)] - env[i]) * (p - i))
    return out


def _centered(env):
    m = sum(env) / len(env) if env else 0.0
    return [v - m for v in env]


def _best_lag(r, c, min_overlap):
    """The lag L (c[i + L] ~ r[i]) with the best normalized correlation, and that value."""
    pr, pc = [0.0], [0.0]
    for v in r:
        pr.append(pr[-1] + v * v)
    for v in c:
        pc.append(pc[-1] + v * v)
    best, best_l = -2.0, 0
    for lag in range(-(len(r) - min_overlap), len(c) - min_overlap + 1):
        i0, i1 = max(0, -lag), min(len(r), len(c) - lag)
        if i1 - i0 < min_overlap:
            continue
        e = (pr[i1] - pr[i0]) * (pc[i1 + lag] - pc[i0 + lag])
        if e <= 0:
            continue
        v = sum(map(mul, r[i0:i1], c[i0 + lag:i1 + lag])) / math.sqrt(e)
        if v > best:
            best, best_l = v, lag
    return best, best_l


def find_tempo(ref, cap, fps=25, ref_seconds=30.0, cap_seconds=90.0, ref_start_s=0.0,
               cap_start_s=0.0, lo=0.6, hi=1.6, top=5):
    """How fast CAP plays REF's material, and where REF starts in it. A list of candidates,
    best first, each {speed, correlation, offset_s}:

      speed     capture speed / reference speed (1.25: the capture plays it 25% fast)
      offset_s  the capture time at which the reference's start (REF_START_S) falls; negative
                when the capture starts after that point
      correlation  1.0 would be a perfect match of the onset envelopes; below about 0.3
                the match is not trustworthy

    The onset envelopes (see `envelope`) of REF_SECONDS of the reference and CAP_SECONDS of
    the capture are correlated while the capture's is stretched by factors from LO to HI
    (1% steps, then 0.1% around the best three). Pure Python: tens of seconds of audio take a
    few seconds; wav_compare-style files of minutes take longer, so keep the windows short."""
    def window(w, start, seconds):
        f0 = int(start * w.rate)
        return Wav(w.path, w.channels, w.rate, w.samples[f0 * w.channels:(f0 + int(seconds * w.rate)) * w.channels])
    if ref.first_active() is None or cap.first_active() is None:
        raise ValueError("both WAVs must contain sound")
    er, fr = envelope(window(ref, ref_start_s, ref_seconds), fps)
    ec, fc = envelope(window(cap, cap_start_s, cap_seconds), fps)
    r = _centered(er)
    if len(r) < 20 or len(ec) < 20:
        raise ValueError("too little audio to find a tempo in")
    minov = max(10, len(r) // 2)

    def at(f):
        c = _centered(_stretch(ec, f * fr / fc))
        v, lag = _best_lag(r, c, min(minov, len(c)))
        return {"speed": f, "correlation": v, "lag": lag}
    coarse, f = [], lo
    while f <= hi:
        coarse.append(at(f))
        f *= 1.01
    coarse.sort(key=lambda d: -d["correlation"])
    picks = []
    for d in coarse:
        if all(abs(d["speed"] / p["speed"] - 1) > 0.02 for p in picks):
            picks.append(d)
        if len(picks) == 3:
            break
    found = list(coarse)
    for p in picks:
        f = p["speed"] * 0.985
        while f <= p["speed"] * 1.015:
            found.append(at(f))
            f += p["speed"] * 0.001
    found.sort(key=lambda d: -d["correlation"])
    out = []
    for d in found:
        if all(abs(d["speed"] / o["speed"] - 1) > 0.005 for o in out):
            out.append({"speed": round(d["speed"], 4), "correlation": round(d["correlation"], 3),
                        "offset_s": round(cap_start_s + d["lag"] / fr / d["speed"] - ref_start_s, 3)})
        if len(out) == top:
            break
    return out


# ---- tones ------------------------------------------------------------------------------------
def goertzel(x, rate, freq):
    """The power (|X|^2) of the DFT bin at FREQ Hz of the sequence X."""
    c = 2 * math.cos(2 * math.pi * freq / rate)
    s1 = s2 = 0.0
    for v in x:
        s1, s2 = v + c * s1 - s2, s1
    return s1 * s1 + s2 * s2 - c * s1 * s2


def _hann(x):
    n = len(x)
    win = [0.5 - 0.5 * math.cos(2 * math.pi * i / n) for i in range(n)]
    return [v * k for v, k in zip(x, win)], sum(win)


def _loudest(x, rate, window_s):
    """The start of the loudest WINDOW_S of X (the tone, not the silence before it)."""
    n = int(window_s * rate)
    if len(x) <= n:
        return 0
    hop = max(1, rate // 4)
    blocks = [sum(map(mul, x[i:i + hop], x[i:i + hop])) for i in range(0, len(x), hop)]
    per = max(1, n // hop)
    best = max(range(0, max(1, len(blocks) - per + 1)), key=lambda b: sum(blocks[b:b + per]))
    return min(best * hop, len(x) - n)


def find_tone(w, freq_hz=None, tol_hz=5.0, window_s=1.0, channel=None, lo_hz=100.0, hi_hz=4000.0):
    """The strongest tone in W's loudest WINDOW_S, by Goertzel with a Hann window.

    With FREQ_HZ, only within +-TOL_HZ of it (a check that a known tone is there); without,
    across LO_HZ..HI_HZ in 5 Hz steps (a search). CHANNEL picks one channel (default the mix).
    Returns {freq_hz, level_db, at_s, purity_db}: the level is the tone's own amplitude in
    dBFS (a full-scale sine reads 0); purity_db is its power over the window's whole power
    (0 = a pure tone, -20 = a tone with ten times its power elsewhere)."""
    x = w.channel(channel) if channel is not None else w.mono()
    if not x:
        raise ValueError("the WAV is empty")
    mean = sum(x) / len(x)
    x = [v - mean for v in x]
    start = _loudest(x, w.rate, window_s)
    seg = x[start:start + int(window_s * w.rate)]
    hx, wsum = _hann(seg)

    def power(f):
        return goertzel(hx, w.rate, f)
    nyq = w.rate / 2.0
    if freq_hz is not None:
        a, b, step_hz = freq_hz - tol_hz, freq_hz + tol_hz, max(tol_hz / 10, 0.05)
    else:
        a, b, step_hz = lo_hz, min(hi_hz, nyq - 1), 5.0
    f0 = max(1.0, a)
    best = max((f0 + i * step_hz for i in range(int((min(b, nyq - 1) - f0) / step_hz) + 1)), key=power)
    best = max((best - step_hz + i * step_hz / 50 for i in range(101)), key=power)
    p = power(best)
    amp = 2 * math.sqrt(max(p, 0.0)) / wsum if wsum else 0.0
    total = sum(v * v for v in hx)
    # a sine of amplitude A, Hann-windowed over N samples, holds power A^2 * 3N/16 in the window
    tone_power = amp * amp * 3 * len(hx) / 16
    purity = 10 * math.log10(tone_power / total) if total > 0 and tone_power > 0 else FLOOR_DB
    return {"freq_hz": round(best, 2), "level_db": round(dbfs(amp), 1), "at_s": round(start / w.rate, 2),
            "purity_db": round(max(purity, FLOOR_DB), 1)}


# ---- steps ------------------------------------------------------------------------------------
def _artifact(run, name):
    """The file the record holds as artifact NAME, else NAME as a path in the project."""
    rel = run.record.data["artifacts"].get(name)
    path = run.record.dir / rel if rel else pathlib.Path(run.project, name)
    if not path.is_file():
        have = ", ".join(sorted(run.record.data["artifacts"])) or "none"
        raise Abort(f"no audio artifact {name!r} in this record (artifacts: {have}); "
                         f"run.audio_collect(...) saves Dolphin's dump, run.collect/run.artifact "
                         f"save any other WAV")
    return path


def _note(run, key, value):
    run.record.data.setdefault("audio", {})[key] = value
    run.record.save()


def _read_or_fail(path):
    try:
        return read_wav(path)
    except NeedsFfmpeg as e:
        raise NotSupported(f"{path} needs ffmpeg to decode: {e}")
    except (OSError, ValueError, EOFError, wave.Error) as e:
        raise StepFailed(f"cannot read {path}: {e}")


@step(needs=("audio_dump",))
def audio_collect(run, name="audio", which="dsp"):
    """End the run and save Dolphin's audio dump as artifact NAME (a WAV). WHICH is "dsp"
    (what the game's DSP made; the one to compare) or "dtk" (streamed disc audio). The scenario
    must turn the dump on: dolphin={"set": ["Dolphin.DSP.DumpAudio=True",
    "Dolphin.DSP.DumpAudioSilent=True"]} (docs/instruments-audio.md). A target without the
    audio_dump feature (a real Wii) skips it: use run.artifact(NAME, PATH) for a WAV recorded
    elsewhere (the capture card)."""
    run.target.stop()          # Dolphin corrects the WAV's header only when it closes
    found = sorted(pathlib.Path(run.target.audio_dump_dir()).glob(f"*_{which}dump.wav"),
                   key=lambda p: p.stat().st_mtime)
    if not found:
        raise StepFailed(f"Dolphin wrote no *_{which}dump.wav: set Dolphin.DSP.DumpAudio=True "
                         f"(and Dolphin.DSP.DumpAudioSilent=True) in the scenario's dolphin={{'set': [...]}}")
    dest = run.record.dir / (name if name.lower().endswith(".wav") else name + ".wav")
    dest.write_bytes(found[-1].read_bytes())
    run.record.artifact(name, dest)


@step()
def audio_matches(run, reference, actual=None, exact=False, tolerance=DEFAULT_TOLERANCE,
                  max_lag_ms=100, peak_tolerance=None, seconds=None):
    """Check the run's audio artifact ACTUAL (default "audio") against REFERENCE, a WAV in the
    project. EXACT: the same samples. Otherwise: B aligned to the reference within MAX_LAG_MS,
    then the RMS difference must be at most TOLERANCE (16-bit steps; also PEAK_TOLERANCE if
    given), over SECONDS from the first sound (default all). The numbers go into run.json."""
    name = actual or "audio"
    path = _artifact(run, name)
    ref = pathlib.Path(run.project, reference)
    if not ref.is_file():
        raise Abort(f"no reference {ref}: record one from a run you trust (copy the "
                         f"artifact {name!r} from its record) and commit it")
    ra, rb = _read_or_fail(ref), _read_or_fail(path)
    try:
        if exact:
            res = compare_exact(ra, rb)
            ok, text = res["identical"], res["reason"]
        else:
            res = compare_tolerant(ra, rb, max_lag_ms=max_lag_ms, duration_s=seconds)
            ok = within(res, tolerance, peak_tolerance)
            text = (f"lag {res['lag_frames']} frames ({res['lag_ms']} ms), RMS {res['rms']} "
                    f"({res['rms_db']} dBFS), peak {res['peak']}, correlation {res['correlation']}; "
                    f"tolerance RMS {tolerance}" + (f", peak {peak_tolerance}" if peak_tolerance is not None else ""))
    except ValueError as e:
        raise StepFailed(str(e))
    res.update(reference=str(reference), mode="exact" if exact else "tolerant", ok=ok)
    _note(run, name, res)
    if not ok:
        raise StepFailed(f"{name} differs from {reference}: {text}")
    return None


@step()
def tone(run, name, freq_hz, min_level=-40.0, tol_hz=5.0, window_s=1.0):
    """Check that audio artifact NAME holds a tone at FREQ_HZ (within TOL_HZ) at least MIN_LEVEL
    dBFS loud, in its loudest WINDOW_S. The frequency, level and purity go into run.json."""
    w = _read_or_fail(_artifact(run, name))
    res = find_tone(w, freq_hz, tol_hz, window_s)
    res.update(wanted_hz=freq_hz, min_level=min_level, ok=res["level_db"] >= min_level)
    _note(run, f"tone:{name}", res)
    text = f"{res['freq_hz']} Hz at {res['level_db']} dBFS (purity {res['purity_db']} dB, at {res['at_s']} s)"
    if not res["ok"]:
        raise StepFailed(f"{name}: no {freq_hz} Hz tone of at least {min_level} dBFS; strongest near "
                         f"it: {text}")
    return None


@comparison("audio")
def compare_records(old, new, opts=None):
    """For each WAV artifact both records hold under one name: the exact comparison, and when
    the samples differ, the aligned RMS and peak difference over the first
    opts["audio_seconds"] (default 10) seconds of sound."""
    seconds = (opts or {}).get("audio_seconds", 10)
    wavs = lambda r: {n: pathlib.Path(r["_dir"]) / p for n, p in (r.get("artifacts") or {}).items()  # noqa: E731
                      if p.lower().endswith(".wav")}
    wx, wy = wavs(old), wavs(new)
    lines = []
    for name in sorted(set(wx) & set(wy)):
        try:
            ax, ay = read_wav(wx[name]), read_wav(wy[name])
            ex = compare_exact(ax, ay)
            lines += [f"audio {name}: {ax.info()} | {ay.info()}", f"  exact: {ex['reason']}"]
            if not ex["identical"] and ex["format_a"] == ex["format_b"]:
                t = compare_tolerant(ax, ay, duration_s=seconds)
                lines.append(f"  aligned: lag {t['lag_frames']} frames ({t['lag_ms']} ms), RMS {t['rms']} "
                             f"({t['rms_db']} dBFS), peak {t['peak']}, correlation {t['correlation']} "
                             f"(first {seconds:g} s of sound)")
        except (OSError, ValueError, EOFError, wave.Error, NeedsFfmpeg) as e:
            lines.append(f"audio {name}: cannot compare: {e}")
    return lines or None
