# K40 / alioth 6.18.32 bring-up

Status: reference baseline and alioth stage-0/1 offline DT checks **passed**. Experimental panel/touch compilation is tracked in `alioth/experimental/`. **No alioth-ready kernel or flash package exists on this branch yet.**

## Current target: HyperOS 4

The target is Redmi K40 / alioth with a HyperOS 4 port and the verified Linux 6.18.32 source baseline. The user explicitly requested continuing source work without requiring boot.img, vendor_boot.img or dtbo.img. Those files are not prerequisites for driver porting or compilation. The MIUI-derived stage-0/1 memory map below remains historical offline evidence; it must not be assumed to be the HyperOS layout.

Pinned reference `KirinNova/alioth-ack618` at `bf1fd2b56c59f3ce5f6f7c6e51f4d380eecbacd4` supplies useful AMS667XX01 and FT8756 candidates. The experimental directory documents corrections, provenance and remaining hardware limitations. The reference project's rolling ACK download does not replace this tree's fixed 6.18.32 baseline. Its ADSP/ramoops layout, board IDs and power wiring remain unverified for the target ROM.

## Verified reference build

Actions run [49258438205](https://github.com/TImisima/android_kernel_xiaomi_/actions/runs/49258438205), source commit `3244012c8d87e1277728c56ab2b1f4bbc10e7ea9`, completed successfully. Downloaded artifact archive digests matched the GitHub API values. ARM64 Image size is 38,152,200 bytes (SHA256 `0f0bd7824f592064457d9e287326e1f3c1c0828d976e7d8783dd91ccfecab4f2`); final psyche DTB is 177,193 bytes; all 93 modules have the same `6.18.32-android16-5-gb1e96f99cc54-ab14268190` vermagic release. This validates file structure and release consistency, NOT module loading or device boot.

## Alioth stage 0

- Independent `sm8250-xiaomi-alioth-stage0.dts`, compiled only by `python3 alioth/validate_stage0.py` (requires cpp/dtc/fdtget).
- Correct board ID 44, fixed CDSP/SLPI/ADSP/SPSS/secure-heap layout, ramoops 4 MiB at `0xb0000000`, and display dump reservation at `0xb0400000`.
- Checks fixed-region non-overlap and excludes psyche L3A / ST touch nodes. Display, GPU, remote processors, camera and PCIe remain disabled. Other upstream reservations are provisional; UFS/USB supply, live display splash and firmware maps still require review. This is an incomplete offline test tree, not a boot candidate.
- Early embedded DT replacement now requires equal two-cell board IDs. A reference psyche DT cannot replace an alioth firmware DT solely because both use SM8250. On mismatch it keeps firmware DT; that fallback does NOT make the original downstream firmware DT compatible with upstream drivers.
- No personal device images, raw logs, account credentials or ramdisks are part of these commits. The supplied boot image is a TWRP/SKKK Recovery environment, not a confirmed MIUI backup. A matching bootable-ROM boot/vendor_boot backup and rollback plan are prerequisites for any future device test.

The `main` branch remains the upstream Xiaomi 12X (psyche) source snapshot. This development branch starts by testing whether that reference source and all external modules build reproducibly on Ubuntu 24.04 / LLVM 18. Its artifacts are explicitly labelled **PSYCHE REFERENCE — NOT FOR K40** and must not be flashed on alioth.

## Alioth stage 1 (offline wiring candidate)

Reference regression [49313319680](https://github.com/TImisima/android_kernel_xiaomi_/actions/runs/49313319680) passed at commit `953a2e7a15f9caace4bf74d00674ad5223e26eb4`. Both downloaded archive digests match GitHub; Image SHA256 is `3af72e54477ff26e94a5a122415870cd638af7eb2de02525acbad6200f30a8ed`, final DTB is unchanged, and all 93 module release markers agree. This is a build regression pass, not execution proof of the board-ID guard.

`sm8250-xiaomi-alioth-stage1.dts` inherits stage 0 and adds candidate UFS/ICE resources and PM8150 rails; primary USB is restricted to high-speed peripheral mode. Resource and supply references come from the pinned public downstream `kona.dtsi`, `kona-mtp.dtsi`, `kona-regulators.dtsi`, and `kona-usb.dtsi`, translated to 6.18 driver names. ICE is consumer-owned MMIO (`std`/`ice`) with nine clock rates per OPP, supported by this tree's ICE driver. No psyche postprocessing script is used.

Run `python3 alioth/validate_stage1.py` for DT compilation and static MMIO/clock/supply/voltage/non-overlap checks. These checks are **not** a full DT schema validation and cannot prove physical supply sequencing, regulator parent votes, reset behavior, USB PHY tuning, ICE key compatibility or encrypted userdata access. Display, touch, remoteproc, GPU and camera remain disabled. Full memory map and Android vendor ABI remain unresolved. No alioth Image, boot image, installer, userdata access or device flashing is performed.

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
