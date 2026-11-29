# Source and license notices

This directory is an offline Windows bring-up component, not a functioning
Pad 7 hardware driver. It performs no SPI, GPIO, firmware upload or input injection.

- `vendor/nvt_touch_core.cpp` and `.hpp` originate from
  [ianchb/xiaomi-sheng-thp](https://github.com/ianchb/xiaomi-sheng-thp), commit
  `34046210932d654a4c0df0121ecc31c008f8148c`, Apache-2.0.
  Its license is retained as `vendor/LICENSE.Apache-2.0`.
- Four patches and `vendor/touch-thp-packet.hpp` originate from
  [MCC45TR/uke-linux-hardware-support](https://github.com/MCC45TR/uke-linux-hardware-support),
  commit `5e583fe91832e0079e7cd4dbe4dfc684a62902b1`.
  File-level GPL-2.0-or-later notices take precedence over the repository's
  general MIT license. The Linux geometry reference is kept for attribution
  and comparison, not compiled.
- The local Windows wrapper, including geometry admission, is distributed
  under GPL-3.0-or-later, combining the GPL-2.0-or-later and Apache-2.0 components.
  See `COPYING.GPL-3.0` and the individual source notices.
- Local portability changes: Windows BCrypt replaces OpenSSL for the exact
  configuration hash check; bounded mask shifts use `size_t{1}`; decoding a
  known 16-bit counter uses an explicit cast. No packet layout or algorithm
  thresholds were changed.
- OEM calibration, baseline captures and controller firmware remain external
  local inputs. They are not copied into this directory or embedded in binaries.

This work does not establish physical touch, pen, multi-contact accuracy,
interrupt routing, suspend/resume or panel compatibility.
