# Upstream Sources and Reference Repositories

This document records open implementations and research projects used for cross-validation of the USB protocol, calibration and architecture of Hantek 1008C.

---

## 1. Consulted Repository

### 1.1. vk4tmz / hantek-1008c
* **URL:** `https://github.com/vk4tmz/hantek-1008c.git`
* **Branch:** `main`
* **Commit SHA:** `23d4c2378622527fd3e524d1b443ff7253effb87`
* **License:** GNU General Public License v3.0 (GPL-3.0)
* **Componentes Relevantes:**
  - `docs/protocol.md`: Registration of USB commands, packages and responses confirmed in physical hardware.
  - `docs/windows-official-timebase-map.md`: Mapping of the time/div ladder (`A3=00` to `A3=28`) and command structure `AC`.
  - `docs/a2-range-analysis.md` and `docs/a2-range-calibration.md`: Input scale analysis and channel calibration persistence.
  - `docs/acquisition-modes.md`: Triggered Modes (block sampling in internal RAM), continuous Scan and Roll.
  - `tools/`: Python Scripts (`probe_queries.py`, `ping.py`, `decode_reply.py`) for JSONL interaction and capture.
  - `udev/60-hantek-1008c.rules`: Permission rules on Linux.
* **Hardware observations:** Developed and validated directly against a Hantek 1008C (`0783:5725`) bench unit.

---

### 1.2. vk4tmz / libsigrok-forked (PR #301)
* **URL:** `https://github.com/vk4tmz/libsigrok-forked.git`
* **Branch:** `feature/hantek-1008c-upstream`
* **Commit SHA:** `cc935c700ec538538bd7886f04b18156296cd379`
* **Pull Request:** [sigrokproject/libsigrok#301](https://github.com/sigrokproject/libsigrok/pull/301)
* **License:** GNU General Public License v3.0 or later (GPL-3.0-or-later)
* **Important Code Paths:**
  - `src/hardware/hantek-1008c/api.c`: Implementation of the API of the libsigrok driver (scan, config, acquisition start/stop).
  - `src/hardware/hantek-1008c/protocol.c`: USB protocol state machine, command mount (`A0`, `AA`, `A2`, `A3`, `AC`, `A4`, `A5`, `A6`, `C6`, `F3`), data reception and deinterlacing.
  - `src/hardware/hantek-1008c/protocol.h`: Definitions of constants, context structures and options.
  - `tests/hantek_1008c.c`: Acquiring and calibration regression test suite.
  - `contrib/sigrok-hantek-1008c-calibrate`: Single channel calibration utility.
* **Technical specifications:**
  - Unparalleled channel handling (3, 5, 7): hardware transfers "dummy lanes" rounding to even numbers, which the driver discards.
  - Final auxiliary word removal in Roll mode.
  - Keepalive periodic via opcode `0xF3` every ~250 ms.

---

### 1.3. mfg92 / hantek1008py
* **URL:** `https://github.com/mfg92/hantek1008py.git`
* **Branch:** `master`
* **Commit SHA:** `302e45ad9d47dafec8a57c36aaca0b76647b221d`
* **Apache License:** 2.0
* **Componentes Relevantes:**
  - `hantek1008/hantek1008.py`: Pure Python implementation using `pyusb` for channel configuration and reading.
  - `csvexport.py`: Simple export script for CSV.
* **Ressalves:** Initial implementation with primary focus on simple continuous acquisition of selected channels; does not contemplate fine persistent calibration or generator state machine.

---

### 1.4. vk4tmz / pulseview_forked (PR #132)
* **URL:** `https://github.com/vk4tmz/pulseview_forked.git`
* **Branch:** `feature/device-mode-selector`
* **Commit SHA:** `a0f5852235f910f9ef2685947942cff97a5b4b08`
* **Pull Request:** [sigrokproject/pulseview#132](https://github.com/sigrokproject/pulseview/pull/132)
* **License:** GNU General Public License v3.0 or later (GPL-3.0-or-later)
* **Componentes Relevantes:**
  - Modifications in the PulseView graphical interface to display acquisition mode selectors (`Triggered`, `Scan`, `Roll`), channel voltage bands and floating point trigger level adjustment.

---

## 2. Use of references and licensing
- The LibreScope1008C code was written for this project, guided by the USB captures, the analysis of the original software and the tests with the equipment. The above implementations were consulted for cross-validation. The project does not document a formal *clean room* process with separate teams.
- No file of these references is versioned in this repository. They were kept in `.work/references/`, outside the versioning.
- In 28/11/2026, API of GitHub identified GPL-3.0 in the three vk4tmz and Apache-2.0 repositories in mfg92/hantek1008py in the standard branch. The distinction between `-only` and `-or-later` above comes from the original file query and has not been reconferred. The effectively included component inventory is in [`license-inventory.md`](../licenses/license-inventory.md) and the materials origin in [`provenance.md`](../licenses/provenance.md).
