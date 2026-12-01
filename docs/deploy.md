# Cloud demo: the simulator with voice control on a small VM

A public, password-protected copy of the simulator so friends can try BeachRef
without hardware: the LED page, the admin page, and **voice control in the
browser** (hold to talk).

```
phone / laptop browser ──HTTPS :8080──> Caddy ──> app (server.py --voice) ──> beachref_sim
   mic → 16 kHz WAV                   password        │  Vosk: local commands (no LLM)
   replies: clips / browser speech                    └─ Gemini: everything else
```

- **Nothing is built on the VM.** GitHub Actions builds the image
  ([`deploy/Dockerfile`](../deploy/Dockerfile),
  [`sim-image.yml`](../.github/workflows/sim-image.yml)) and publishes it as
  `ghcr.io/evgenyapuzikov/beachref-sim`. The VM pulls it and runs it with
  [`deploy/docker-compose.yml`](../deploy/docker-compose.yml).
- **One shared board**, like the real one on a court: everyone who opens the
  page sees and controls the same match.
- **Voice** works like the board: local commands
  ([local_commands.md](local_commands.md)) are recognised by Vosk (the
  stand-in for ESP-SR MultiNet) and answered with pre-recorded clips, for
  free. Anything else goes to the Gemini referee with the tool contract, and
  the browser speaks its reply. Without a key, only local commands work.
- **Ports:** HTTPS on **8080**; **80** is used for the Let's Encrypt check and
  redirects to HTTPS. 443 is not used.

## Limits and secrets

| | |
|---|---|
| Password | Browser login (Caddy basic auth) on everything except `/garmin-score` and `/watch` |
| Watch token | `BEACHREF_WATCH_TOKEN` in `.env` (applied at every start): then `/watch` and `/garmin-score` need it. The admin page can change it too, but the demo keeps secrets in memory only, so that lasts until the next restart |
| Admin PIN | `BEACHREF_ADMIN_PIN`, set at first start: protects `/admin/` settings |
| Gemini key | `GEMINI_API_KEY` in `deploy/.env` on the VM only: never in git or the image |
| Voice requests | 20 per minute, everyone together (`BEACHREF_VOICE_PER_MINUTE`) |
| AI referee requests | 300 per UTC day (`BEACHREF_LLM_PER_DAY`); after that, local commands still work |
| Clip length | 6 s; one voice request at a time |

Use a **separate Google AI Studio project** for the key, with a budget alert,
so a leaked password can cost at most that project's budget. Each AI referee
turn is one or a few Flash-Lite requests.

`/garmin-score` and `/watch` stay open (no password), as on the board, so a
watch can reach them: they can only change the score. Scanners do probe the
port, so **set a watch token** (`BEACHREF_WATCH_TOKEN` in `.env`) before sharing the URL with a watch app
([watch_protocol.md](watch_protocol.md)). The third-party app's payload is
still being mapped ([garmin_payload.md](garmin_payload.md)).

## 1. Prepare the VM (once)

Ubuntu 24.04, 2 GB RAM or more (netcup VPS nano works). As a sudo user:

```sh
# SSH: keys only, no root login
echo "PermitRootLogin no" | sudo tee /etc/ssh/sshd_config.d/00-hardening.conf
sudo sshd -t && sudo systemctl reload ssh          # then check a NEW login works

# 2 GB swap: a memory spike slows down instead of killing a process
sudo fallocate -l 2G /swapfile && sudo chmod 600 /swapfile && sudo mkswap /swapfile && sudo swapon /swapfile
echo "/swapfile none swap sw 0 0" | sudo tee -a /etc/fstab
echo "vm.swappiness=10" | sudo tee /etc/sysctl.d/99-swappiness.conf && sudo sysctl -p /etc/sysctl.d/99-swappiness.conf

# fail2ban (SSH scanners)
sudo apt-get install -y fail2ban

# Docker from Docker's repository
sudo install -m 0755 -d /etc/apt/keyrings
sudo curl -fsSL https://download.docker.com/linux/ubuntu/gpg -o /etc/apt/keyrings/docker.asc
echo "deb [arch=$(dpkg --print-architecture) signed-by=/etc/apt/keyrings/docker.asc] https://download.docker.com/linux/ubuntu $(. /etc/os-release && echo $VERSION_CODENAME) stable" \
  | sudo tee /etc/apt/sources.list.d/docker.list
sudo apt-get update && sudo apt-get install -y docker-ce docker-ce-cli containerd.io docker-buildx-plugin docker-compose-plugin
sudo usermod -aG docker $USER                       # log out and in again
echo '{"log-driver":"json-file","log-opts":{"max-size":"10m","max-file":"3"}}' | sudo tee /etc/docker/daemon.json
sudo systemctl restart docker
```

Firewall (the provider's or `ufw`): allow 22, 80 and 8080 in.

The VM needs a DNS name that points to its IP, for the certificate. netcup
gives every VPS one (`v<number>.powersrv.de`); otherwise use a free DuckDNS
name or your own domain.

Let's Encrypt issues at most 50 certificates a week per registered domain,
and all netcup customers share `powersrv.de`, so it often refuses ("too many
certificates (50) already issued"). Caddy then gets one from ZeroSSL instead,
which needs `ACME_EMAIL` in `.env`.

## 2. Install

```sh
mkdir -p ~/beachref && cd ~/beachref
for f in docker-compose.yml Caddyfile .env.example; do
  curl -fsSLO "https://raw.githubusercontent.com/evgenyapuzikov/beach-volley-ai-scoreboard/main/deploy/$f"
done
cp .env.example .env && chmod 600 .env
docker run --rm caddy:2 caddy hash-password --plaintext 'the-password-for-friends'
nano .env        # SITE_HOST, ACME_EMAIL, BASIC_AUTH_HASH (in single quotes), GEMINI_API_KEY, BEACHREF_ADMIN_PIN, BEACHREF_WATCH_TOKEN
docker compose pull && docker compose up -d
docker compose logs -f                              # Ctrl+C to stop watching
```

Open `https://<SITE_HOST>:8080/` and log in. The first start takes a minute
while Caddy gets the certificate.

The image is pulled from GitHub's registry. If the package is private, either
make it public (GitHub → Packages → beachref-sim → Package settings → Change
visibility) or log in once on the VM with a token that only has
`read:packages`: `docker login ghcr.io -u <github user>`.

## 3. Update, check, stop

```sh
cd ~/beachref
docker compose pull && docker compose up -d         # newest image from main (the match in progress is kept)
docker compose ps                                   # "healthy"?
docker compose logs --tail 50 app                   # each voice request is logged in one line
docker compose logs -f app | grep -E "garmin:|watch:"  # watch requests, with their payload
docker compose down                                 # stop (match, settings and certificate are kept)
```

Pin a version with `IMAGE_TAG=<commit sha>` in `.env`.

**Rotate the key or password:** edit `.env`, then `docker compose up -d`.
**Reset all data** (match history, players, admin PIN):
`docker compose down && docker volume rm beachref_beachref-data`.

## Run the same locally

Without Docker (laptop mic works on `localhost` without HTTPS):

```sh
pip install -r simulator/voice/requirements-server.txt
python3 simulator/server.py --voice                 # Gemini key from simulator/voice/.env, if any
python3 simulator/server.py --voice --llm none      # local commands only
```

Or build the image yourself: `docker build -f deploy/Dockerfile -t beachref-sim .`
