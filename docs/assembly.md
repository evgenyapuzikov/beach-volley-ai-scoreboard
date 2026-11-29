# Hardware Assembly Guide — Beach Volley AI Scoreboard

This guide covers electrical assembly, bench testing, beach-proofing, and court deployment for the **Waveshare `ESP32-S3-RGB-Matrix`** controller and **LYSONLED Outdoor P5 (64×32, 320×160 mm, 1/8-scan)** LED panel.

> **Read Before Powering On:**
> 1. Always disconnect USB-C power before plugging or unplugging the HUB75 ribbon or 5V power cables.
> 2. **Mandatory multimeter check:** Never trust red/black wire colors across different manufacturers—always verify `+5V` and `GND` polarity with a multimeter before connecting the LED panel.
> 3. Do not run the panel at high brightness off a laptop USB port (0.5–0.9 A limit). Use a **5V / 3A+** USB-C powerbank or wall adapter for bright tests.

---

## 1. Bill of Materials (BOM)

### Core Electronics (Ordered)
| Item | Exact Spec | Included in Box |
| :--- | :--- | :--- |
| **Outdoor LED Panel** | LYSONLED Outdoor P5, `320 × 160 mm`, `64 × 32` px, SMD1921, **1/8 scan**, >4,500 nits, IP65 silicone front | Panel, 16-pin HUB75 flat ribbon cable, 5V power lead, rear silicone rubber beading |
| **Controller Board** | Waveshare `ESP32-S3-RGB-Matrix` (32 MB Flash, 16 MB PSRAM, dual MEMS mics + ES7210 AEC, ES8311 codec, HUB75, 5V 2-pin VH3.96 output (a.k.a. "VH4")) | Driver board, **8Ω 5W speaker**, 4-pin SH1.0 cable, mounting screws |

### Local Consumables & Mounting Checklist
Grab these small parts locally before assembly:

- [ ] **2× Wago 221-413** (3-way lever splicing connectors) — tool-free splice for `+5V`, `GND`, and the parallel capacitor
- [ ] **1× Electrolytic Capacitor:** `1000 µF`, `16V` (or `10V` minimum) — prevents ESP32 brownout resets during bright banners + loud speaker output
- [ ] **1× VH3.96 2-pin female pigtail cable** (16–18 AWG) — connects the Waveshare 5V output header to the Wago splice if the panel's power lead arrives with bare ends or fork lugs
- [ ] **1× IP65 ABS Waterproof Junction Box:** `~115 × 90 × 55 mm` (or `158 × 90 × 40 mm`) — mounts off-center on the rear of the panel
- [ ] **4× M4 Machine Screws + Washers/Nylon Spacers:** Check thread depth in the panel's rear M4 brass inserts first (typically `M4 × 6 mm` to `M4 × 10 mm` depending on box wall thickness; screws must **never** bottom out against the LED PCB)
- [ ] **Acoustic Windscreen & Sand Mesh:** Small piece of **open-cell acoustic foam** (e.g., cheap headset mic foam cover) for the mic ports + breathable **nylon mesh / speaker cloth** for the speaker grille
- [ ] **1× Rubber Cable Grommet** (8–10 mm ID) — seals the bottom USB-C cable exit against blowing sand
- [ ] **Power:** Short, thick **USB-C cable rated ≥ 3A** + **10,000–20,000 mAh USB-C powerbank** (5V / 3A output) + small hanging pouch/carabiner
- [ ] **Stand:** Portable aluminum floor tripod (`0.5 m` for windy beaches or `1.5 m` for higher visibility) + spring-loaded **110–180 mm tablet tripod clamp** (standard 1/4-inch thread)

### Tools Needed
- Digital multimeter (DC voltage mode)
- Wire stripper (if trimming power leads)
- Drill with `4 mm`, `5 mm`, and `8–10 mm` bits (for mic ports, speaker grille, mounting holes, and grommet)
- Phillips screwdriver
- Hot glue or neutral-cure silicone adhesive (for acoustic foam and speaker mesh)

---

## 2. Electrical Wiring Overview

```text
  [ USB-C Powerbank (5V / 3A+) ]
               │  (Short 3A+ USB-C cable)
               ▼
  ┌──────────────────────────────┐
  │ Waveshare ESP32-S3-RGB-Matrix│
  │  • Dual MEMS Mics (onboard)  │
  │  • Speaker Header ───────────┼──► [ 8Ω 5W Speaker ]
  │  • HUB75 Header ─────────────┼──► 16-pin Ribbon ──► [ P5 Panel: "IN" Port ]
  │  • 5V Out (VH3.96 2-pin) ────┼──┬── (+5V, Red) ───► [ P5 Panel: +5V ]
  └──────────────────────────────┘  │  [ 1000µF 16V ]   (Long leg = +5V, White stripe = GND)
                                    └── (GND, Black) ─► [ P5 Panel: GND ]
```

**Why the 1000 µF Capacitor Matters:**
Digits on a black background draw ~1.5–2.5 A, but flashing a bright yellow `SWITCH` banner while the 5W speaker speaks and Wi-Fi transmits causes microsecond current spikes. Powerbanks take milliseconds to react, so the 5V rail sags; a deep enough sag pulls the board's 3.3 V regulator output down far enough to trip the ESP32-S3 brown-out detector and reboot it. Bridging a `1000 µF 16V` capacitor across `+5V` and `GND` absorbs those spikes locally.

---

## 3. Step-by-Step Assembly

### Step 1: Unbox & Inspect Components

![Step 1: Components Checklist](images/step1-components.jpg)

> *Illustration only: the controller is drawn as a generic ESP32 dev board, not the Waveshare board.*

1. Lay out all components on a clean, dry surface.
2. Locate the **two 16-pin HUB75 sockets** on the back of the LYSONLED P5 panel and identify the **`IN`** socket (marked with directional data arrows) and the **`OUT`** socket.
3. Inspect the panel's white **5V power socket** and note the `+5V` and `GND` markings printed directly on the rear PCB silkscreen.
4. Check the loose end of the panel's included 5V power lead: if it terminates in fork lugs or bare wires rather than a 2-pin VH3.96 plug, prepare your VH3.96 pigtail and two Wago 221-413 connectors for Step 2.

---

### Step 2: Polarity Check & 1000 µF Capacitor Splice

![Step 2: Polarity Check and Capacitor Wiring](images/step2-polarity-capacitor.jpg)

> ⚠️ **The text below is authoritative, not this illustration.** The drawing of the GND Wago (bottom right) shows red wires entering it, which is wrong: only black/GND wires and the capacitor's striped (−) leg go into the GND Wago. Corrected image pending.

1. **Keep the LED panel completely disconnected.**
2. Plug your VH3.96 pigtail into the Waveshare board's 5V output header and power the Waveshare board alone via USB-C.
3. Set your multimeter to **DC Volts (20V range)** and touch the **red probe** to the positive wire and **black probe** to the ground wire. Confirm the readout says **`+5.0V`** (not `-5.0V`).
4. **Unplug USB-C power.**
5. Splice the verified Waveshare 5V output wires to the LYSONLED panel's 5V power cable using two **3-way Wago 221-413** connectors (one connector for `+5V`, one for `GND`), double-checking that `+5V` maps to the `+5V` pin on the panel PCB.
6. Insert the **`1000 µF 16V` electrolytic capacitor** into the empty third lever slot of each Wago connector:
   - **Long unmarked leg (`+`)** → **`+5V` (Red)** Wago connector.
   - **Short leg on the white `−` stripe side** → **`GND` (Black)** Wago connector.
   - *Double-check capacitor polarity before applying power—reversed electrolytic capacitors will fail violently.*

---

### Step 3: Bench Test Wiring (Before Enclosure)

![Step 3: Bench Test Wiring](images/step3-bench-wiring.jpg)

Keep USB-C power **unplugged** while connecting everything on your desk:

1. **HUB75 Data Cable:** Connect the 16-pin flat ribbon cable from the Waveshare HUB75 port to the P5 panel's **`IN`** socket (the plastic notch enforces orientation). Leave **`OUT`** empty.
2. **5V Power Cable:** Plug the verified `+5V`/`GND` power lead into the panel's white power socket.
3. **Speaker:** Click the included **8Ω 5W speaker** connector into the Waveshare board's speaker header.
4. **First Power-Up & Flashing:**
   - **When flashing from a laptop USB port:** Keep panel brightness low in firmware (`setBrightness8(40)`–`64`) so total current stays under 0.5–0.9 A.
   - **When testing outdoor brightness & audio:** Power via a **5V / 3A+** USB-C powerbank. *(If your board revision has a second, power-only USB-C port, you can power through it while reading serial logs over the data port; verify this against the Waveshare `ESP32-S3-RGB-Matrix` schematic first, per CLAUDE.md's pinout rule.)*
5. Verify that:
   - The `1/8-scan` (`FourScanPanel`) mapper displays clean, unscrambled rows.
   - Voice wake-word detection and speaker audio work cleanly.
   - Wi-Fi connects and `http://beachref.local` loads on your phone.

---

### Step 4: Beach-Proof Rear Enclosure & Acoustic Ports

![Step 4: Beach-Proof Rear Box and Acoustic Ports](images/step4-rear-enclosure.jpg)

> ⚠️ **Illustration only:** the ribbon appears to run to the **OUT** socket. It must plug into **IN** (see Step 3). Corrected image pending.

The front of the Outdoor P5 panel is already IP65 silicone-potted waterproof. The rear box shields the controller, speaker, and Wago splice from blowing sand without blocking the tripod clamp or muffling the microphones.

1. **Plan Off-Center Placement (Critical):**
   - Position the IP65 ABS box on the **left or right third** of the panel's rear face.
   - Leave the **center vertical strip completely bare**—your tripod's spring tablet clamp needs this flat center zone to grip the 160 mm tall panel securely.
2. **Drill Enclosure Ports Before Mounting Electronics:**
   - **Dual Mic Ports:** Align the Waveshare board's dual MEMS microphone edge with one side wall of the box, drill two `4–5 mm` holes directly opposite the mics, and glue a thin patch of **open-cell acoustic foam** over the outside to cut coastal wind rumble and block sand.
   - **Speaker Grille:** Drill a small grid of `4 mm` holes where the 8Ω 5W speaker sits, glue breathable **nylon mesh / speaker cloth** on the **inside** behind the holes, and secure the speaker snugly against the wall (using the sealed box behind it as an acoustic chamber increases outdoor volume).
   - **HUB75 Ribbon & 5V Pass-Through:** Cut a clean slot on the box edge facing the panel's `IN` port for the flat ribbon and 5V lead, then seal any gap with tape or a small foam strip.
   - **Bottom-Exit USB-C Port:** Drill an `8–10 mm` hole on the **bottom wall** of the box and fit the rubber grommet so gravity keeps spray and sand out.
3. **Mount the Box to the Panel:**
   - Attach the box base to the panel's rear M4 brass mounting inserts using M4 screws + washers.
   - **Screw depth check:** Test-thread an M4 screw by hand first to ensure it never bottoms out against the back of the LED PCB; add washers or short nylon spacers if needed.
4. **Secure Internals & Close Lid:**
   - Mount the Waveshare board on standoffs (or insulated mounting tape) inside the box, tuck the Wago connectors and capacitor securely so nothing rattles, connect the ribbon/power/speaker leads, route the USB-C cord down through the bottom grommet, and close the gasketed lid.

---

### Step 5: Court Setup on Tripod & Sand

![Step 5: Court Setup on Tripod and Sand](images/step5-court-setup.jpg)

> *Illustration only: the board graphics show an early layout. The current scoreboard design is in [display_ui.md](display_ui.md).*

1. **Mount to Tripod:** Open the spring-loaded **110–180 mm tablet clamp** vertically across the clear center zone of the 160 mm tall panel and tighten the ball head/tilt lock.
2. **Stabilize Against Coastal Wind:**
   - Spread the tripod legs wide and push the feet **5–10 cm** into the sand.
   - Hang your **USB-C powerbank** in a mesh pouch from the tripod's center column hook—this keeps the powerbank out of the sand, shortens the USB-C cord run, and acts as a stabilizing counterweight.
   - On very windy days, keep the tripod height low (~0.5 m) to reduce wind leverage.
3. **Optimal Court Position:**
   - Place the scoreboard **2–3 meters** off the net post angled slightly toward both sides of the court. This keeps the dual MEMS microphones within reliable voice range while keeping the 4,500-nit digits effortlessly readable from **8+ meters** away.

---

## 4. Quick Hardware Troubleshooting

| Symptom | Likely Cause | Fix |
| :--- | :--- | :--- |
| **Panel stays completely dark** | Ribbon cable plugged into `OUT`, or missing 5V power | Unplug USB-C; move 16-pin ribbon to **`IN`**; re-check `+5.0V` at the panel socket with a multimeter. |
| **Image appears garbled or rows are doubled/swapped** | Firmware configured for indoor `1/16-scan` instead of outdoor `1/8-scan` | Enable `ESP32-HUB75-MatrixPanel-DMA`'s `1/8-scan` (`FourScanPanel` / `VirtualMatrixPanel`) mapping in firmware. |
| **ESP32 randomly reboots on bright banners or loud speech** | 5V voltage sag under current spike | Verify the `1000 µF 16V` capacitor is firmly seated in the Wago connectors, use a shorter 3A+ USB-C cable, and confirm the powerbank port outputs `5V / 3A`. |
| **Wake word rarely triggers outdoors** | Mics sealed inside plastic or overwhelmed by wind noise | Confirm the two `4–5 mm` holes align directly with the onboard MEMS mics and are covered with **open-cell** foam (never closed-cell packing foam). |
