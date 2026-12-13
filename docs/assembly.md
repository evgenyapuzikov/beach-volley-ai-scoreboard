# Hardware Assembly Guide — Beach Volley AI Scoreboard

This guide covers electrical assembly, bench testing, beach-proofing, and court deployment for the **Waveshare `ESP32-S3-RGB-Matrix`** controller and the **LYSONLED Outdoor P5 (64×32, 320×160 mm, 1/8-scan)** LED panel. Firmware details are in [firmware.md](firmware.md), pins in [pinout.md](pinout.md).

> **Read before powering on:**
> 1. Always unplug USB-C power before plugging or unplugging the HUB75 ribbon or the 5V power cables.
> 2. **Mandatory multimeter check:** never trust red/black wire colours across manufacturers. Always verify `+5V` and `GND` polarity with a multimeter before connecting the LED panel (Step 2).
> 3. Don't run the panel bright from a laptop USB port (0.5–0.9 A). Use a **5V / 3A+** USB-C powerbank or wall adapter for bright tests.
> 4. **Never show full-white test patterns from a powerbank:** the panel can draw up to **8.2 A** at full white. The scoreboard itself (coloured digits on black) is designed to stay around 1–1.6 A.

---

## 1. Bill of Materials (BOM)

### Core electronics (ordered)
| Item | Exact spec | Included in box |
| :--- | :--- | :--- |
| **Outdoor LED panel** | LYSONLED Outdoor P5, `320 × 160 mm`, `64 × 32` px, SMD1921, **1/8 scan**, >4,500 nits, IP65 silicone front | Panel, 16-pin HUB75 flat ribbon cable, 5V power lead, rear silicone sealing gasket |
| **Controller board** | Waveshare `ESP32-S3-RGB-Matrix` (ESP32-S3-N32R16: 32 MB flash, 16 MB PSRAM; dual MEMS mics via ES7210 ADC (echo cancellation in software); ES8311 codec; HUB75 port; 2-pin 5V output, JST-VH style, rated up to 10 A; SHTC3 temperature/humidity sensor; PCF85063 clock; BOOT and RESET buttons) | Driver board and the **8Ω 5W speaker** (check the rest against the box contents) |

### Local consumables & mounting checklist
Grab these small parts locally before assembly:

- [ ] **2× Wago 221-413** (3-way lever connectors): tool-free splice for `+5V`, `GND` and the parallel capacitor
- [ ] **1× electrolytic capacitor:** `1000 µF`, `16V` (`10V` minimum): prevents brown-out resets during bright banners + loud speaker output
- [ ] **1× 2-pin VH (3.96 mm) female pigtail** (16–18 AWG): connects the board's 5V output to the Wago splice if the panel's power lead ends in bare wires or fork lugs
- [ ] **1× IP65 ABS junction box:** `~115 × 90 × 55 mm` (or `158 × 90 × 40 mm`), **light-coloured**, mounted off-centre on the back of the panel
- [ ] **4× M4 machine screws + washers/nylon spacers:** check the thread depth of the panel's rear M4 inserts first (typically `M4 × 6 mm` to `M4 × 10 mm` depending on box wall thickness; screws must **never** bottom out against the LED PCB)
- [ ] **Acoustic windscreen & sand mesh:** a small piece of **open-cell acoustic foam** (e.g. a cheap headset mic cover) for the mic ports + breathable **nylon mesh / speaker cloth** for the speaker grille
- [ ] **1× rubber cable grommet** (8–10 mm inner diameter): seals the bottom USB-C cable exit against blowing sand
- [ ] **Power:** short, thick **USB-C cable rated ≥ 3A** + **10,000–20,000 mAh USB-C powerbank** (5V / 3A output) + a small mesh pouch or carabiner
- [ ] **Stand:** portable aluminium floor tripod (`0.5 m` for windy beaches or `1.5 m` for better visibility) + spring-loaded **110–180 mm tablet clamp** (standard 1/4-inch thread)
- [ ] *Optional, later:* a coin cell / small battery for the clock chip's SH1.0 connector, so match history has the right time without internet

### Tools needed
- Digital multimeter (DC voltage mode)
- Wire stripper (if trimming power leads)
- Drill with `4 mm`, `5 mm` and `8–10 mm` bits (mic ports, speaker grille, grommet)
- Phillips screwdriver
- Hot glue or neutral-cure silicone (for the acoustic foam and speaker mesh)

---

## 2. Electrical Wiring Overview

```text
  [ USB-C powerbank (5V / 3A+) ]
               │  (short 3A+ USB-C cable)
               ▼
  ┌──────────────────────────────┐
  │ Waveshare ESP32-S3-RGB-Matrix│
  │  • Dual MEMS mics (onboard)  │
  │  • Speaker header ───────────┼──► [ 8Ω 5W speaker ]
  │  • HUB75 header ─────────────┼──► 16-pin ribbon ──► [ P5 panel: "IN" socket ]
  │  • 5V out (2-pin VH) ────────┼──┬── (+5V, red) ───► [ P5 panel: +5V ]
  └──────────────────────────────┘  │  [ 1000µF 16V ]   (long leg = +5V, white stripe = GND)
                                    └── (GND, black) ─► [ P5 panel: GND ]
```

**Why the 1000 µF capacitor matters:**
Coloured digits on black draw about **1–1.6 A** (the firmware's power budget: ~1.1 A average, ~1.6 A worst case at full brightness, to be measured at bring-up). But a bright yellow `SWITCH` banner, the 5W speaker and Wi-Fi transmitting at the same moment cause short current spikes. A powerbank needs milliseconds to react, so the 5V rail sags; a deep enough sag pulls the board's 3.3 V supply down and trips the ESP32-S3 brown-out detector, which reboots it. A `1000 µF 16V` capacitor across `+5V` and `GND` absorbs those spikes locally.

---

## 3. Step-by-Step Assembly

### Step 1: Unbox & inspect components

![Step 1: Components checklist](images/step1-components.jpg)

> *Illustration: the controller is drawn as a generic ESP32 board, not the Waveshare board.*

1. Lay out all components on a clean, dry surface.
2. Find the **two 16-pin HUB75 sockets** on the back of the P5 panel and identify **`IN`** (marked with data-direction arrows) and **`OUT`**.
3. Find the panel's white **5V power socket** and note the `+5V` and `GND` markings printed on the rear PCB.
4. Check the loose end of the panel's 5V power lead: if it ends in fork lugs or bare wires rather than a 2-pin VH plug, prepare the VH pigtail and the two Wago 221-413 connectors for Step 2.

---

### Step 2: Polarity check & 1000 µF capacitor splice

![Step 2: Polarity check and capacitor splice](images/step2-polarity-capacitor.jpg)

**A. Polarity check (panel disconnected)**

1. **Keep the LED panel completely disconnected.**
2. Plug the VH pigtail into the board's 5V output and power **the board alone** via USB-C.
3. Set the multimeter to **DC volts (20 V range)**. Red probe on the red wire, black probe on the black wire. It must read **`+5.0 V`**; `-5.0 V` means the wires are swapped.
4. **Unplug USB-C power.**

**B. Splice (power off)**

5. Join the board's 5V output wires to the panel's power lead with the two **Wago 221-413**: one Wago for `+5V` (red from the board + red to the panel), one for `GND` (black + black). Double-check that `+5V` ends up on the panel's `+5V` pin.
6. Put the **`1000 µF 16V` capacitor** into the free third slot of each Wago:
   - **Long leg (`+`)** → the **`+5V` (red)** Wago.
   - **Short leg on the white `−` stripe side** → the **`GND` (black)** Wago.
   - *Check capacitor polarity before applying power: a reversed electrolytic capacitor fails violently.*

---

### Step 3: Bench test (before the enclosure)

![Step 3: Bench test wiring](images/step3-bench-wiring.jpg)

Keep USB-C power **unplugged** while connecting everything on the desk:

1. **HUB75 data cable:** 16-pin ribbon from the board's HUB75 port to the panel's **`IN`** socket (the plastic key sets the orientation). Leave **`OUT`** empty.
2. **5V power:** plug the verified `+5V`/`GND` lead into the panel's white power socket.
3. **Speaker:** plug the **8Ω 5W speaker** into the board's speaker header.
4. **First flash** (see [firmware.md](firmware.md), "Build"):
   - If the computer doesn't detect the board, hold **BOOT**, plug in USB-C, then release BOOT.
   - **From a laptop USB port**, keep the panel dim: set `BEACHREF_BRIGHTNESS` to about `40` in `idf.py menuconfig` → *BeachRef* (it is the level used for 100 % on the admin page).
   - **For full-brightness and audio tests**, power from a **5V / 3A+** powerbank. *(The board has two USB-C ports, labelled **USB** (data: flashing, log, debugging; see docs/firmware.md) and **Power**. Use **Power** for the powerbank; whether both may be plugged in at once is not confirmed yet: check the schematic in [pinout.md](pinout.md) first.)*
5. **First boot and Wi-Fi:**
   - With no network saved, the board opens the open Wi-Fi hotspot **`BeachRef-Setup`** and scrolls `192.168.4.1` on the panel.
   - Join it with your phone; the admin page should open by itself (otherwise browse to `http://192.168.4.1`).
   - On the **Wi-Fi** tab, add your phone hotspot (or another network), then **set an admin PIN** under *Settings → Security*.
   - Once connected, the panel scrolls `beachref.local` and the board's IP once; `http://beachref.local` (or that IP) then opens the admin page.
6. **Verify:**
   - Rows are clean and unscrambled (1/8-scan wiring). If not, see Troubleshooting.
   - The demo match plays until you score from the admin page or a watch; the first point starts a real match at 0-0, which the board announces.
   - Speaker audio and voice: after Phase 4C (wake word, [local voice commands](local_commands.md)).

---

### Step 4: Beach-proof rear enclosure & acoustic ports

![Step 4: Beach-proof rear box and acoustic ports](images/step4-rear-enclosure.jpg)

The front of the P5 panel is already IP65 silicone-potted. The rear box shields the board, speaker and Wago splice from blowing sand without blocking the tripod clamp or muffling the microphones.

1. **Plan off-centre placement (critical):**
   - Put the box on the **left or right third** of the panel's back.
   - Keep the **centre vertical strip completely bare**: the spring clamp needs this flat zone to grip the 160 mm tall panel.
2. **Drill the box before mounting electronics:**
   - **Mic ports:** line up the board's MEMS microphone edge with one side wall, drill two `4–5 mm` holes directly opposite the mics, and glue a thin patch of **open-cell acoustic foam** over the outside against wind rumble and sand.
   - **Speaker grille:** drill a small grid of `4 mm` holes where the speaker sits, glue breathable **nylon mesh / speaker cloth** on the **inside**, and fix the speaker snugly against the wall (the closed box behind it acts as an acoustic chamber and makes it louder).
   - **Ribbon & 5V pass-through:** cut a clean slot in the box edge facing the panel's `IN` socket for the ribbon and power lead, then seal the gap with tape or a foam strip.
   - **USB-C exit:** drill an `8–10 mm` hole in the **bottom wall** and fit the rubber grommet, so gravity keeps spray and sand out.
   - Every hole lowers the box's IP65 rating; foam, mesh and the bottom exit keep it beach-proof, not waterproof. Don't leave it out in heavy rain.
3. **Mount the box:**
   - Fix the box to the panel's rear M4 inserts with M4 screws + washers.
   - **Screw depth check:** turn each screw in by hand first and make sure it never bottoms out against the LED PCB; add washers or short nylon spacers if needed.
4. **Secure the internals & close the lid:** mount the board on standoffs (or insulated tape), tuck the Wago splice and capacitor in so nothing rattles, connect ribbon / power / speaker, route the USB-C cable through the bottom grommet, and close the gasketed lid.

**Heat:** the box sits behind a panel in full sun. The board's temperature sensor reads the inside of the box, and the firmware dims the panel from **55 °C** (down to 10 % at 65 °C, where the status pixel turns red). A light-coloured box, shade when possible, and nothing covering the panel's back beyond the box help it stay bright.

---

### Step 5: Court setup on tripod & sand

![Step 5: Court setup on tripod and sand](images/step5-court-setup.jpg)

> *The panel shows a real frame from the scoreboard's own display code: Sharks 14 – Gulls 12 in the team colours, the serving player's number between the scores, sets won under each score and the match clock at the bottom ([display_ui.md](display_ui.md)).*

1. **Mount on the tripod:** open the spring-loaded **110–180 mm clamp** vertically across the clear centre strip of the 160 mm tall panel and tighten the ball head / tilt lock.
2. **Stabilise against coastal wind:**
   - Spread the legs wide and push the feet **5–10 cm** into the sand.
   - Hang the **powerbank** in a mesh pouch from the centre column: it stays out of the sand, shortens the USB-C run and acts as a counterweight.
   - On very windy days keep the tripod low (~0.5 m) to reduce leverage.
3. **Position on court:**
   - Place the scoreboard **2–3 m** from the net post, angled slightly toward both halves of the court. This keeps the microphones within voice range while the digits stay readable from **8+ m**.
   - Avoid pointing the panel straight into the low sun; the louvres help, but a slight angle away from the sun keeps contrast high.

---

## 4. Quick Hardware Troubleshooting

| Symptom | Likely cause | Fix |
| :--- | :--- | :--- |
| **Panel stays completely dark** | Ribbon in `OUT`, no 5V at the panel, or the panel's shift-register chip needs another driver | Unplug USB-C; move the ribbon to **`IN`**; re-check `+5.0 V` at the panel socket. Still dark: `idf.py menuconfig` → *BeachRef* → *LED panel shift-register driver* → **FM6126A**. |
| **Rows scrambled, doubled or swapped** | Wrong scan wiring for this 1/8-scan panel | `idf.py menuconfig` → *BeachRef* → *LED panel scan wiring*: switch between **1/8 scan, 32 px, full-width segments** (default) and **1/8 scan, 32 px, 16 px interleaved segments**. |
| **Colours swapped (e.g. red shows blue)** | Panel's colour order differs | Note which colours swap and report it; the R/G/B mapping is checked at bring-up ([firmware.md](firmware.md)). |
| **Board reboots on bright banners or loud speech** | 5V sag during current spikes | Check the `1000 µF 16V` capacitor is seated in both Wagos, use a shorter 3A+ USB-C cable, and confirm the powerbank port gives `5V / 3A`. |
| **Panel gets dimmer by itself on hot days** | Overheat protection: the box is above 55 °C | Expected. Shade the box, use a light-coloured box, check nothing covers the panel's back. |
| **Computer doesn't see the board for flashing** | Not in download mode | Hold **BOOT** while plugging in USB-C, then release. |
| **`beachref.local` doesn't open** | Phone or network without mDNS, or the board isn't on your network | Use the IP the panel scrolls after connecting. If the board can't reach a saved network it opens **`BeachRef-Setup`** again: join it and check the Wi-Fi tab. |
| **Wake word rarely triggers outdoors** (Phase 4C) | Mics sealed in plastic or drowned by wind noise | Check the two `4–5 mm` holes line up with the onboard mics and are covered with **open-cell** foam (never closed-cell packing foam). |
