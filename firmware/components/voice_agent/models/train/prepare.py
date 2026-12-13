#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepares microWakeWord training data for "Hey Beach Ref" (README.md).

Steps (each skipped when its output exists, so a rerun continues):
  samples    Piper TTS (LibriTTS-R generator, ~900 voices): the wake word in
             a few spellings, plus look-alike phrases as negatives
  real       recordings made with record.py (--real DIR): a third of the
             prompts kept aside as holdout/ (testing with evaluate.py only),
             the rest trimmed to the speech: wake clips as positives,
             look-alikes and talk as negatives
  noise      room impulse responses and background audio for augmentation
  features   augmented 40-channel spectrograms (RaggedMmap) for training,
             validation and testing
  config     training_parameters.yaml for microwakeword.model_train_eval

Run in the training venv, from the work directory (default ~/mww-train):
  python prepare.py [--work DIR] [--positives 10000] [--steps samples,noise,...]
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

# Spellings that make Piper say it the way players will ("Ref" as in referee).
WAKE_SPELLINGS = ["hey beach ref", "hey beach reff", "hey beech ref"]
# Close but not the wake word: trained as negatives so they do not trigger.
LOOKALIKES = [
    "hey beach", "beach ref", "hey ref", "hey chef", "hey jeff", "peach ref",
    "hey reach", "beach referee", "hey teach", "the beach ref", "hey peach",
    "beach", "hey breath", "he's a beach ref",
    # Round 2: these woke the first model in real recordings ("hey ...each").
    "hey bitch", "hey beach ball", "hey each", "hey speech", "hey preach",
    "hey beach boys", "hey, beach time", "hey beach volley", "hey bleach",
    "hey reef", "hey beef", "beach rest", "hey wreck",
]
GENERATOR = "piper-sample-generator/models/en_US-libritts_r-medium.pt"


def filled(d):
    """A directory that exists and has files (an interrupted step leaves it empty)."""
    return Path(d).is_dir() and any(Path(d).iterdir())


def run(cmd):
    print("+", " ".join(cmd), flush=True)
    # The generator imports its sibling package piper_train from the clone.
    env = dict(os.environ, PYTHONPATH="piper-sample-generator")
    subprocess.run(cmd, check=True, env=env)


def piper(text, count, out_dir, batch):
    out = Path(out_dir)
    if out.exists() and len(list(out.glob("*.wav"))) >= count:
        return
    out.mkdir(parents=True, exist_ok=True)
    run([sys.executable, "-m", "piper_sample_generator", text, "--model", GENERATOR,
         "--max-samples", str(count), "--batch-size", str(batch),
         "--length-scales", "0.8", "0.9", "1.0", "1.1", "1.25",
         "--noise-scales", "0.5", "0.667", "0.8",
         "--output-dir", str(out)])


def step_samples(args):
    per = args.positives // len(WAKE_SPELLINGS)
    for i, text in enumerate(WAKE_SPELLINGS):
        piper(text, per, f"samples/positive/{i}", args.batch)
    for i, text in enumerate(LOOKALIKES):
        piper(text, args.lookalikes, f"samples/lookalike/{i}", args.batch)


def to_wav_16k(paths, out_dir):
    """Decodes audio files into 16 kHz 16-bit mono WAVs."""
    import datasets
    import numpy as np
    import scipy.io.wavfile
    from tqdm import tqdm

    out = Path(out_dir)
    out.mkdir(exist_ok=True)
    ds = datasets.Dataset.from_dict({"audio": [str(p) for p in paths]})
    ds = ds.cast_column("audio", datasets.Audio(sampling_rate=16000))
    for i in tqdm(range(len(ds)), desc=out.name):
        try:
            row = ds[i]["audio"]
        except Exception as e:  # a broken file: skip it
            print("skip", paths[i], e)
            continue
        a = np.asarray(row["array"])
        if a.ndim > 1:
            a = a.mean(axis=0)
        name = Path(str(paths[i])).stem + ".wav"
        scipy.io.wavfile.write(out / name, 16000, (np.clip(a, -1, 1) * 32767).astype(np.int16))


def parquet_to_wav_16k(path, out_dir):
    """Every audio cell of a Hugging Face Parquet file to 16 kHz mono WAVs."""
    import io

    import librosa
    import numpy as np
    import pyarrow.parquet as pq
    import scipy.io.wavfile
    import soundfile as sf
    from tqdm import tqdm

    out = Path(out_dir)
    out.mkdir(exist_ok=True)
    table = pq.read_table(path)
    col = next(c for c in table.column_names if c.lower() in ("audio", "flac", "wav"))
    for i, cell in enumerate(tqdm(table.column(col).to_pylist(), desc=out.name)):
        try:
            a, sr = sf.read(io.BytesIO(cell["bytes"]), dtype="float32", always_2d=True)
        except Exception as e:  # a broken clip: skip it
            print("skip", i, e)
            continue
        a = a.mean(axis=1)
        if sr != 16000:
            a = librosa.resample(a, orig_sr=sr, target_sr=16000)
        scipy.io.wavfile.write(out / f"{i:05d}.wav", 16000, (np.clip(a, -1, 1) * 32767).astype(np.int16))


def step_noise(args):
    """Augmentation sources as in microWakeWord's notebook. NOTE: AudioSet and
    FMA are for non-commercial use: replace them before a shipped model."""
    import datasets
    import numpy as np
    import scipy.io.wavfile
    from tqdm import tqdm

    if not filled("mit_rirs"):
        Path("mit_rirs").mkdir(exist_ok=True)
        rirs = datasets.load_dataset("davidscripka/MIT_environmental_impulse_responses", split="train", streaming=True)
        for row in tqdm(rirs, desc="mit_rirs"):
            name = row["audio"]["path"].split("/")[-1]
            scipy.io.wavfile.write(f"mit_rirs/{name}", 16000, (row["audio"]["array"] * 32767).astype(np.int16))
    if not filled("audioset_16k"):
        # One shard of AudioSet's balanced set (Parquet, audio bytes inside).
        Path("audioset").mkdir(exist_ok=True)
        shard = "audioset/bal_train09.parquet"
        if not Path(shard).exists():
            run(["wget", "-q", "-O", shard,
                 "https://huggingface.co/datasets/agkphysics/AudioSet/resolve/main/data/bal_train/09.parquet"])
        parquet_to_wav_16k(shard, "audioset_16k")
    if not filled("fma_16k"):
        Path("fma").mkdir(exist_ok=True)
        z = "fma/fma_xs.zip"
        if not Path(z).exists():
            run(["wget", "-q", "-O", z, "https://huggingface.co/datasets/mchl914/fma_xsmall/resolve/main/fma_xs.zip"])
        run([sys.executable, "-m", "zipfile", "-e", z, "fma"])  # no unzip needed
        to_wav_16k(sorted(Path("fma").glob("**/*.mp3")), "fma_16k")


def features(input_dir, out_dir, train_repeat=2):
    """Augmented spectrograms of every clip under input_dir, split 80/10/10;
    each training clip is augmented train_repeat times."""
    from mmap_ninja.ragged import RaggedMmap
    from microwakeword.audio.augmentation import Augmentation
    from microwakeword.audio.clips import Clips
    from microwakeword.audio.spectrograms import SpectrogramGeneration

    if Path(out_dir, "testing", "wakeword_mmap").exists():
        return
    clips = Clips(input_directory=input_dir, file_pattern="**/*.wav", max_clip_duration_s=None,
                  remove_silence=False, random_split_seed=10, split_count=0.1)
    augmenter = Augmentation(
        augmentation_duration_s=3.2,
        augmentation_probabilities={
            "SevenBandParametricEQ": 0.1, "TanhDistortion": 0.1, "PitchShift": 0.1, "BandStopFilter": 0.1,
            "AddColorNoise": 0.1, "AddBackgroundNoise": 0.75, "Gain": 1.0, "RIR": 0.5,
        },
        impulse_paths=["mit_rirs"], background_paths=["fma_16k", "audioset_16k"],
        background_min_snr_db=-5, background_max_snr_db=10, min_jitter_s=0.195, max_jitter_s=0.205)
    for split, name, repeat, slide in (("training", "train", train_repeat, 10), ("validation", "validation", 1, 10),
                                       ("testing", "test", 1, 1)):
        out = Path(out_dir, split)
        out.mkdir(parents=True, exist_ok=True)
        # slide 10: the same clip shifted by 1..10 frames, as the streaming
        # model sees it; testing runs the streaming model itself.
        spec = SpectrogramGeneration(clips=clips, augmenter=augmenter, slide_frames=slide, step_ms=10)
        RaggedMmap.from_generator(out_dir=str(out / "wakeword_mmap"),
                                  sample_generator=spec.spectrogram_generator(split=name, repeat=repeat),
                                  batch_size=100, verbose=True)


def speech_span(a, frame=320):
    """(start, end) sample of the speech in a clip, or None: frames well above
    the clip's own noise floor (10th percentile of 20 ms RMS)."""
    import numpy as np

    n = len(a) // frame
    if n < 5:
        return None
    env = np.sqrt((a[: n * frame].astype(np.float32).reshape(n, frame) ** 2).mean(axis=1))
    loud = np.where(env > max(4 * np.percentile(env, 10), 60))[0]
    if len(loud) < 5:  # under 0.1 s: no real speech
        return None
    return loud[0] * frame, (loud[-1] + 1) * frame


def step_real(args):
    """Splits record.py's recordings: every third prompt (both mics) goes to
    holdout/ untouched; the rest, trimmed to speech +- 0.2 s, to
    samples/real_wake (wake word alone) and samples/real_negative."""
    import shutil
    import wave

    import numpy as np

    if not args.real or filled("samples/real_wake"):
        return
    kept = dropped = 0
    for path in sorted(Path(args.real).glob("*/*/*.wav")):
        kind, speaker = path.parent.name, path.parent.parent.name
        prompt = int(path.name.split("_")[0])
        if prompt % 3 == 0:
            dest = Path("holdout", speaker, kind)
            dest.mkdir(parents=True, exist_ok=True)
            shutil.copy2(path, dest / path.name)
            continue
        if kind == "wake" and "any_distance" in path.name:
            continue  # wake word + command: no clean end, testing only
        with wave.open(str(path)) as w:
            a = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16)
        span = speech_span(a)
        if span is None:
            dropped += 1
            continue
        pad = 3200  # 0.2 s
        a = a[max(0, span[0] - pad): span[1] + pad]
        out = Path("samples", "real_wake" if kind == "wake" else "real_negative", f"{speaker}_{kind}_{path.name}")
        out.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(out), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(16000)
            w.writeframes(a.tobytes())
        kept += 1
    print(f"real recordings: {kept} trimmed for training, {dropped} without speech dropped; holdout/ for testing")


def step_features(args):
    features("samples/positive", "features/positive")
    features("samples/lookalike", "features/lookalike")
    if filled("samples/real_wake"):
        # Few clips, many augmented copies each.
        features("samples/real_wake", "features/real_wake", train_repeat=20)
        features("samples/real_negative", "features/real_negative", train_repeat=10)


def step_config(args):
    import yaml

    def feat(d, weight, truth, strategy="random"):
        return {"features_dir": d, "sampling_weight": weight, "penalty_weight": 1.0, "truth": truth,
                "truncation_strategy": strategy, "type": "mmap"}

    real = []
    if Path("features/real_wake").exists():
        real = [feat("features/real_wake", 2.0, True, "truncate_start"),
                feat("features/real_negative", 6.0, False, "truncate_start")]
    config = {
        "window_step_ms": 10,
        "train_dir": "trained_models/hey_beach_ref",
        "features": [
            feat("features/positive", 2.0, True, "truncate_start"),
            feat("features/lookalike", 6.0, False, "truncate_start"),
            *real,
            feat("negative_datasets/speech", 10.0, False),
            feat("negative_datasets/dinner_party", 10.0, False),
            feat("negative_datasets/no_speech", 5.0, False),
            feat("negative_datasets/dinner_party_eval", 0.0, False, "split"),  # validation/testing only
        ],
        "training_steps": [args.train_steps],
        "positive_class_weight": [1],
        "negative_class_weight": [20],
        "learning_rates": [0.001],
        "batch_size": 128,
        "time_mask_max_size": [0], "time_mask_count": [0],
        "freq_mask_max_size": [0], "freq_mask_count": [0],
        "eval_step_interval": 500,
        "clip_duration_ms": 1500,
        "target_minimization": 0.9,
        "minimization_metric": None,
        "maximization_metric": "average_viable_recall",
    }
    with open("training_parameters.yaml", "w") as f:
        yaml.dump(config, f)
    print("wrote training_parameters.yaml")


STEPS = {"samples": step_samples, "real": step_real, "noise": step_noise, "features": step_features,
         "config": step_config}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--work", default=os.path.expanduser("~/mww-train"))
    ap.add_argument("--positives", type=int, default=12000)
    ap.add_argument("--lookalikes", type=int, default=800, help="samples per look-alike phrase")
    ap.add_argument("--real", help="record.py's output folder (<speaker>/<kind>/*.wav)")
    ap.add_argument("--batch", type=int, default=50, help="Piper batch size (6 GB GPU: 50)")
    ap.add_argument("--train-steps", type=int, default=20000)
    ap.add_argument("--steps", default=",".join(STEPS))
    args = ap.parse_args()
    os.chdir(args.work)
    for s in args.steps.split(","):
        print(f"== {s}", flush=True)
        STEPS[s](args)


if __name__ == "__main__":
    main()
