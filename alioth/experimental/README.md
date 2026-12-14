# Experimental Alioth display and touch modules

Target: Redmi K40 / alioth, HyperOS 4 port, Linux 6.18.32.

These are compile-only candidates. They are deliberately outside the normal
reference build, and no DT node is enabled by this directory. A successful
build checks kernel APIs, symbol imports and module linking; it does not prove
display output, touch events, suspend/resume, or Android vendor HAL compatibility.

Source reference: KirinNova/alioth-ack618 commit
`bf1fd2b56c59f3ce5f6f7c6e51f4d380eecbacd4` (v0.3-console).
Original driver authors and GPL-2.0-only notices are preserved in each file.

## FT8756

- Uses a 62-byte report: two header bytes plus ten six-byte records. The last
  record ends at offset 61. CRC bytes are transfer framing, not report data.
- Allocates reusable, aligned SPI buffers once. Checks controller transfer limits.
- Restarts CRC on each retry, returns failed CRC/status/transport errors, and
  copies payload only after validation.
- Validates slot IDs, duplicate IDs, event types and active count before reporting.
- Requires application ID 0x5652. No ROM entry, firmware upload, ID bypass,
  forced regulator power cycle or panel-follower support is implemented.
- Gets interrupt polarity from DT. Uses two explicit supplies, vdd and vcc_i2c,
  matching public downstream alioth-sm8250.dtsi and focaltech_core.c at
  AstideLabs/android_kernel_xiaomi_sm8250 commit
  4e1230f38b8379ca08cc70d2ac04b56d1dd50970 (L10C / L1C respectively).
  That driver's fts_reset_proc drives TLMM33 physically low then high; this
  candidate therefore requires reset-gpios with GPIO_ACTIVE_LOW. No active
  DT node is installed yet. Reference vio/lab/ibb names are not retained.
- Suspends using register 0xa5 value 0x03, synchronizes IRQ handling, releases
  slots and verifies application ID after resume reset. Runtime behavior and
  persistent-error slot recovery remain to be tested on hardware.

## AMS667XX01

- Keeps the pinned vendor 0x9d/0x9e DSC initialization as one candidate path,
  removes subsequent duplicate generic PPS/compression writes and sends
  display-on only from enable(). No claim of verified host/panel PPS agreement.
- Stores the DSC configuration per panel instance, guards missing CRTC state,
  serializes power/backlight operations, and restores DSI flags on write errors.
- Cleans up supplies and reset on initialization failure, and powers down even
  if entering sleep fails. Preserves the reference 120/90 Hz modes; 60 Hz stays
  disabled as in the source because its timing was reported to flicker.

## Compile check

The alioth-drivers workflow restores the exact configuration and Module.symvers
from successful baseline run 49321941351, verifying the diagnostics ZIP SHA256
and source commit. It prepares the same 6.18.32 tree and builds both external
modules with W=1 and normal modpost symbol/version checks. It does not rebuild
the reference Image or include either module in the existing 93-module artifact.
This deliberately depends on a retained GitHub Actions artifact; if that artifact
expires, rerun the reference baseline and explicitly update the pinned ID and
hash after verification.

No boot image, DTBO, installer or userdata operation is generated. The earlier
MIUI stage-0/1 memory map is an offline historical reference, not an established
HyperOS 4 memory layout. Missing ROM images do not block source-side work.
