# LocalBox ssl-trust

Based on [network_mitm](https://github.com/969981/network_mitm) by Mary Guillemard and contributors
(commit `c37f83d3260e537ccfb774ddf3e60e22c0d736d5`), licensed under the GNU GPL v2 (see `LICENSE`).
This directory is therefore GPLv2 as well; the rest of LocalBox keeps its own license.

Changes for LocalBox:

- Intercepts the `ssl` service only for Jackbox games (title ids in `networkmitm_main.cpp`, plus
  `sdmc:/switch/localbox/ssl-trust-titles.txt`). Other programs talk to `ssl` directly.
- Every TLS context those games create also trusts the LocalBox CA
  (`sdmc:/switch/localbox/certs/active-ca.pem`, selected from the local CA or `remote-ca.pem`) through `ImportServerPki`. Certificate
  verification stays on; the module has no option to turn it off.
- For games with their own TLS stack, `GetCertificates` offers the LocalBox CA in place of
  `NintendoClass2CAG3` (as network_mitm does), with a bound check on the caller's buffer.
- No traffic capture, no `system_settings.ini` switches; the log is `sdmc:/switch/localbox/ssl-trust.log`.
- Program id `0x4200000000004C43`, so it can be installed next to network_mitm's files (only one
  of them can intercept `ssl` at a time).

- The selected CA is reloaded for new TLS contexts; each SSL worker gets its own copy.
- Extra title IDs are reread so the launcher can add a title while the module is running.
