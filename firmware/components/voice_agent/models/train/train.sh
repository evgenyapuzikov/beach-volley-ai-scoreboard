#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Trains "Hey Beach Ref" (README.md) after prepare.py. Resumes from the last
# checkpoint; the quantized streaming model ends up in
#   trained_models/hey_beach_ref/tflite_stream_state_internal_quant/stream_state_internal_quant.tflite
# Model shape: microWakeWord's MixedNet as used for its published models.
# run_train.py = microwakeword.model_train_eval + a fix for 6 GB GPUs.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
cd "${1:-$HOME/mww-train}"
. .venv/bin/activate
python "$here/run_train.py" \
  --training_config=training_parameters.yaml \
  --train "${TRAIN:-1}" \
  --restore_checkpoint 1 \
  --test_tf_nonstreaming 0 \
  --test_tflite_nonstreaming 0 \
  --test_tflite_nonstreaming_quantized 0 \
  --test_tflite_streaming 0 \
  --test_tflite_streaming_quantized 1 \
  --use_weights best_weights \
  mixednet \
  --pointwise_filters "64,64,64,64" \
  --repeat_in_block "1,1,1,1" \
  --mixconv_kernel_sizes "[5],[7,11],[9,15],[23]" \
  --residual_connection "0,0,0,0" \
  --first_conv_filters 32 \
  --first_conv_kernel_size 5 \
  --stride 3
