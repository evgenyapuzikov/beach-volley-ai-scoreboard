# Wake word "Hey Beach Ref" (microWakeWord)

`../hey_beach_ref.tflite` is the board's wake word model: a microWakeWord
MixedNet streaming model, int8 in / uint8 out, 62 KB. The board runs it with
`voice_agent::MicroWake` (TensorFlow Lite Micro) and decides with
`voice::WakeDetector` (average of 5 inferences ≥ 0.95, ~1 s cool-off).

## Current model (round 2, 2026-12-14)

- **Positives:** 12,000 Piper samples (LibriTTS-R generator, ~900 voices;
  "hey beach ref" in three spellings), plus real recordings of one speaker
  made through the board's mics (`record.py`), trimmed, augmented 20×.
- **Negatives:** 27 look-alike phrases × 800 Piper samples ("hey beach",
  "hey teach", "hey bitch", "beach ref", ...), the speaker's real look-alikes
  and talk, and microWakeWord's negative sets (speech, dinner party, no
  speech).
- **Training:** 20,000 steps, ~40 min on an RTX 1000 Ada laptop GPU (6 GB).
- **Results:**
  - On a third of the real recordings held out from training: every wake
    word caught (the only "miss" had no speech in it); at 0.95 no look-alike
    or talk clip woke it.
  - microWakeWord's own test, synthetic voices and ~5 h of dinner-party
    audio: at 0.95 5.7 % missed, 1.3 false wakes per hour.
  - Round 1 (synthetic data only) caught 54 % of the same held-out recordings
    and woke on "hey beach": real recordings made the difference.

**Not for sale as is:** the augmentation and negative data include AudioSet,
FMA and WHAM! clips, which are for non-commercial use only. Before shipping,
retrain with commercially usable noise (e.g. MUSAN, CC-BY FSD50K) and more
speakers.

## Retrain

WSL Ubuntu with an NVIDIA GPU, Python 3.12, work directory `~/mww-train`:

```sh
python3 -m venv ~/mww-train/.venv && . ~/mww-train/.venv/bin/activate
cd ~/mww-train
git clone https://github.com/kahrendt/microWakeWord && pip install -e ./microWakeWord
pip install 'git+https://github.com/whatsnowplaying/audio-metadata@d4ebb238e6a401bb1a5aaaac60c9e2b3cb30929f'
pip install 'tensorflow[and-cuda]' torch torchaudio piper-phonemize-cross==1.2.1
git clone https://github.com/rhasspy/piper-sample-generator
wget -O piper-sample-generator/models/en_US-libritts_r-medium.pt \
  https://github.com/rhasspy/piper-sample-generator/releases/download/v2.0.0/en_US-libritts_r-medium.pt
pip install -r <repo>/firmware/components/voice_agent/models/train/requirements-pins.txt
# microWakeWord's negative feature sets (~5.7 GB, 25 GB unpacked) into negative_datasets/:
# dinner_party, dinner_party_eval, no_speech, speech from
# https://huggingface.co/datasets/kahrendt/microwakeword
```

Then, with the scripts from this folder:

| Step | Command |
|---|---|
| Record real samples (Windows, board on the network, admin PIN) | `py record.py --speaker <label>`; saved outside the repo (default `D:\OWS\beachref-voice`) |
| Samples, noise, features, config | `python prepare.py --real /mnt/d/OWS/beachref-voice` |
| Train (resumes from a checkpoint) | `bash train.sh` |
| Test on the held-out recordings | `python evaluate.py trained_models/hey_beach_ref/tflite_stream_state_internal_quant/stream_state_internal_quant.tflite holdout` |

`run_train.py` (used by `train.sh`) is microWakeWord's trainer with one fix:
large validation sets go to a 6 GB GPU in batches. `requirements-pins.txt`
lists the package versions that had to be pinned.

Copy the new model to `../hey_beach_ref.tflite`, set the cutoff in
`listener.cpp` from `evaluate.py`'s table, build.

**Recordings are personal data:** keep them out of the repository.

## Sources and licences

- microWakeWord (Kevin Ahrendt), Apache-2.0: training framework, negative
  feature sets.
- piper-sample-generator (Michael Hansen), MIT; LibriTTS-R voices, CC BY 4.0.
- `esphome/esp-micro-speech-features` (TensorFlow microfrontend), Apache-2.0;
  `espressif/esp-tflite-micro`, Apache-2.0.
- MIT environmental impulse responses; AudioSet (CC BY 4.0, YouTube clips),
  FMA (various CC licences); WHAM! noise (CC BY-NC 4.0) inside the negative
  sets.
