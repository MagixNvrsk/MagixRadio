"""
build_tone.py — Generate the emergency alarm tone (data/alarma.mp3).

The radio plays this tone if Wi-Fi is unavailable or the selected station fails
when an alarm is due. It is an original sound: three synthesised bell notes,
with no third-party recordings.

Requirements: ffmpeg on PATH.

Usage:
  python tools/build_tone.py
"""

import math
import struct
import subprocess
import tempfile
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT_FILE = ROOT / "data" / "alarma.mp3"  # legacy firmware asset path
SAMPLE_RATE = 44100

# (frequency in Hz, start time in seconds): three ascending notes
NOTES = [(659.25, 0.00), (880.00, 0.28), (1318.51, 0.56)]
DURATION = 3.0   # includes silence before the tone repeats
DECAY = 4.0


def bell_tone(frequency, time_s):
    """Generate one bell note with two harmonics that decay at different rates."""
    envelope = math.exp(-DECAY * time_s)
    attack = min(time_s / 0.004, 1.0)  # avoid a click at the start
    return attack * envelope * (
        math.sin(2 * math.pi * frequency * time_s)
        + 0.4 * math.exp(-3 * time_s) * math.sin(2 * math.pi * 2 * frequency * time_s)
        + 0.2 * math.exp(-6 * time_s) * math.sin(2 * math.pi * 3 * frequency * time_s)
    )


def main():
    samples = []
    for index in range(int(DURATION * SAMPLE_RATE)):
        time_s = index / SAMPLE_RATE
        samples.append(sum(
            bell_tone(frequency, time_s - start)
            for frequency, start in NOTES
            if time_s >= start
        ))

    peak = max(abs(sample) for sample in samples)
    pcm_data = b"".join(
        struct.pack("<h", int(sample / peak * 30000))
        for sample in samples
    )

    with tempfile.TemporaryDirectory() as temp_dir:
        wav_file = Path(temp_dir) / "tone.wav"
        with wave.open(str(wav_file), "wb") as wav:
            wav.setnchannels(1)
            wav.setsampwidth(2)
            wav.setframerate(SAMPLE_RATE)
            wav.writeframes(pcm_data)

        subprocess.run([
            "ffmpeg", "-y", "-loglevel", "error", "-i", str(wav_file),
            "-c:a", "libmp3lame", "-b:a", "96k", "-write_xing", "0",
            "-id3v2_version", "0", str(OUTPUT_FILE),
        ], check=True)

    print(f"{OUTPUT_FILE}: {OUTPUT_FILE.stat().st_size / 1024:.0f} KB")


if __name__ == "__main__":
    main()
