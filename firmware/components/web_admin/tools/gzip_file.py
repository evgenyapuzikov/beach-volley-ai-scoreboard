#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gzip one file reproducibly (no name, mtime 0): gzip_file.py SRC DST"""
import gzip
import sys
from pathlib import Path

src, dst = Path(sys.argv[1]), Path(sys.argv[2])
dst.parent.mkdir(parents=True, exist_ok=True)
data = gzip.compress(src.read_bytes(), compresslevel=9, mtime=0)
tmp = dst.with_suffix(dst.suffix + ".tmp")
tmp.write_bytes(data)
tmp.replace(dst)
