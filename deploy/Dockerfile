# BeachRef simulator with voice control, for a small cloud VM (docs/deploy.md).
# Built by .github/workflows/sim-image.yml; the VM only pulls and runs it.
#
#   docker build -f deploy/Dockerfile -t beachref-sim .      (from the repo root)
#
# Contents: the native beachref_sim (the board's C++ engine, display and admin
# code), the Python server and pages, prompts/, synthetic reply clips and the
# small English Vosk model. No secrets: the Gemini key comes from the
# environment at run time.

ARG PYTHON_IMAGE=python:3.12-slim-trixie

# ---- 1. build beachref_sim, the reply clips and fetch the Vosk model --------------------
FROM ${PYTHON_IMAGE} AS build
RUN apt-get update \
 && apt-get install -y --no-install-recommends g++ cmake ninja-build espeak-ng sox curl unzip ca-certificates \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt ./
COPY firmware/components/match_engine firmware/components/match_engine
COPY firmware/components/display_ui firmware/components/display_ui
COPY firmware/components/voice_core firmware/components/voice_core
COPY firmware/components/tournament firmware/components/tournament
COPY firmware/components/admin_core firmware/components/admin_core
COPY simulator/CMakeLists.txt simulator/CMakeLists.txt
COPY simulator/sim simulator/sim
RUN cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBEACHREF_BUILD_TESTS=OFF \
 && cmake --build build --target beachref_sim \
 && strip build/simulator/beachref_sim

COPY prompts prompts
COPY simulator/voice/make_clips.py simulator/voice/make_clips.py
RUN python simulator/voice/make_clips.py --out /out/clips

ARG VOSK_MODEL=vosk-model-small-en-us-0.15
ARG VOSK_SHA256=30f26242c4eb449f948e42cb302dd7a686cb29a3423a8367f99ff41780942498
RUN curl -fsSL -o /tmp/model.zip "https://alphacephei.com/vosk/models/${VOSK_MODEL}.zip" \
 && echo "${VOSK_SHA256}  /tmp/model.zip" | sha256sum -c - \
 && unzip -q /tmp/model.zip -d /tmp \
 && mv "/tmp/${VOSK_MODEL}" /out/vosk-model \
 && rm /tmp/model.zip

# ---- 2. runtime -------------------------------------------------------------------------
FROM ${PYTHON_IMAGE}
ENV PYTHONUNBUFFERED=1 PYTHONDONTWRITEBYTECODE=1 \
    BEACHREF_VOSK_MODEL=/opt/vosk-model
COPY simulator/voice/requirements-server.txt /tmp/requirements.txt
RUN pip install --no-cache-dir -r /tmp/requirements.txt && rm /tmp/requirements.txt \
 && useradd --system --uid 10001 --home-dir /data beachref \
 && mkdir -p /data && chown beachref /data

WORKDIR /app
COPY --from=build /out/vosk-model /opt/vosk-model
COPY --from=build /src/build/simulator/beachref_sim /app/bin/beachref_sim
COPY prompts prompts
COPY web_ui web_ui
COPY simulator/server.py simulator/server.py
COPY simulator/web simulator/web
COPY simulator/voice/*.py simulator/voice/
COPY --from=build /out/clips simulator/voice/clips

USER beachref
VOLUME /data
EXPOSE 8064
HEALTHCHECK --interval=30s --timeout=5s --start-period=30s \
  CMD python -c "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8064/healthz', timeout=4)"
CMD ["python", "simulator/server.py", "--sim", "/app/bin/beachref_sim", "--host", "0.0.0.0", \
     "--port", "8064", "--state", "/data/state.json", "--voice"]
