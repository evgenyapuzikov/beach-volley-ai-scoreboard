#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Runs microwakeword.model_train_eval with one fix for small GPUs.

microWakeWord validates on the whole ambient set (hours of dinner-party
audio) with model.evaluate(numpy_array, ...). Keras copies such an array to
the GPU in one piece, which fails on a 6 GB card ("Failed copying input
tensor ... Dst tensor is not initialized"). Here large arrays are fed as a
tf.data pipeline instead (batches from host memory); results are the same.

Arguments are passed through to microwakeword.model_train_eval (train.sh).
"""
import runpy
import sys

import numpy as np
import tensorflow as tf

_LARGE = 256 * 1024 * 1024  # bytes: arrays above this are streamed

_evaluate = tf.keras.Model.evaluate


def _evaluate_streamed(self, x=None, y=None, batch_size=None, **kwargs):
    if isinstance(x, np.ndarray) and x.nbytes > _LARGE and y is not None:
        bs = batch_size or 32
        n = len(x)

        def batches():
            for i in range(0, n, bs):
                yield x[i:i + bs], y[i:i + bs]

        ds = tf.data.Dataset.from_generator(
            batches,
            output_signature=(tf.TensorSpec((None,) + x.shape[1:], tf.as_dtype(x.dtype)),
                              tf.TensorSpec((None,) + y.shape[1:], tf.as_dtype(y.dtype))))
        return _evaluate(self, ds.prefetch(2), **kwargs)
    return _evaluate(self, x, y, batch_size=batch_size, **kwargs)


tf.keras.Model.evaluate = _evaluate_streamed

if __name__ == "__main__":
    sys.argv[0] = "microwakeword.model_train_eval"
    runpy.run_module("microwakeword.model_train_eval", run_name="__main__", alter_sys=True)
