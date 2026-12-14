# K40 / alioth 6.18.32 bring-up

Status: source audit and reference-build validation. **No alioth-ready kernel or flash package exists on this branch yet.**

The `main` branch remains the upstream Xiaomi 12X (psyche) source snapshot. This development branch starts by testing whether that reference source and all external modules build reproducibly on Ubuntu 24.04 / LLVM 18. Its artifacts are explicitly labelled **PSYCHE REFERENCE — NOT FOR K40** and must not be flashed on alioth.

## Pinned references

- 6.18.32 source: `hanliu660-gif/android_kernel_xiaomi_psyche`, commit `cf192bbd054c0c05580c0e91381025edbe2c9e98`.
- alioth downstream hardware reference: `AstideLabs/android_kernel_xiaomi_sm8250`, branch `android17-aptusitu`, commit `4e1230f38b8379ca08cc70d2ac04b56d1dd50970` (Linux 4.19.325, not Linux 6.18).

## Required work before an alioth test image

1. Decode target boot / DTBO and compare boot-time memory, reserved regions, command line and firmware paths. An Android v3 boot header does not contain a DTB field; identify where the target actually obtains its DTB before choosing a packaging method.
2. Implement alioth-specific DT and prevent psyche's unconditional same-SoC embedded-DT takeover from selecting another board's hardware layout. Reuse only verified common SoC resources.
3. Port the alioth K11A panel command sequences and FocalTech touch driver; psyche L3A / ST FTS are not interchangeable.
4. Validate built-in device-mapper, fscrypt, metadata encryption, UFS ICE, verity, USB and pstore support against the target ramdisk / fstab. Never attempt to load 4.19 vendor modules into 6.18.
5. Evaluate userspace / kernel ABI compatibility for KGSL, QSEE, audio, modem, Wi-Fi and camera. A mainline driver for the same chip is not necessarily compatible with proprietary Android vendor HALs.
6. Build and validate matched modules; test with a recovery plan and target-device console / crash logs. Keep SELinux enforcing by default; do not erase DTBO or userdata as a substitute for adaptation.

A successful reference build proves neither alioth hardware support nor that the existing MIUI installation can boot. Device testing and firmware/ROM integration are separate gates. User bugreports, images, secrets and personal device data are not committed to this repository.
