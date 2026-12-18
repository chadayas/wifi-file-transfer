# WiFi Transfer roadmap

**Next: Phase 3 — transfer management.** Prioritize browser delivery from laptop to phone. Keep this checklist current as features land. See [Build & Run](README.md#build--run) for setup.

**Goal:** Send files in either direction between a laptop and a phone on the same Wi-Fi. The laptop runs the C++ server. The phone uses its browser, with no native app or receiver script required on the phone.

## Phase 1 — Desktop dashboard (complete)

- [x] Preserve original filenames and number duplicates without overwriting files.
- [x] Start the GTK4 dashboard and server together with `./build/s`.
- [x] Keep terminal-only operation with `./build/s --headless` or `./build/s --hl`.
- [x] Show a locally generated QR code, server address, port and running status.
- [x] Copy the URL and open the downloads folder from the dashboard.
- [x] Show live page visits, uploads, forwarding results, received files and errors.
- [x] Stop the dashboard's server when the window closes.

The dashboard uses GTK4 through Python bindings (`py/dashboard.py`). The C++ server sends events through a local pipe (`SharedState::report` in `src/inc/shared.hpp`). Keep networking independent of the GUI so both launch modes continue to work.

## Phase 2 — Client management (complete)

- [x] Send `POST /heartbeat` every 5 seconds from the upload and success pages using `frontend/presence.js`.
- [x] Share a random session ID across tabs and refreshes using a session cookie. Track browser sessions independently of `SharedState::devices` and IP address.
- [x] Show an active count, IP address, best-effort device/browser label, join time and last activity in the dashboard.
- [x] Use a monotonic clock for inactivity after 15 seconds. Remove inactive records after 30 minutes without a heartbeat. Retain at most 256 sessions.
- [x] Report joins, inactivity and returns without logging every heartbeat. A suspended browser may appear inactive even on the same Wi-Fi.

**Regression checks:** Run `g++ -std=c++17 -pthread tests/presence.cpp -o build/presence-test && ./build/presence-test` after building. Open two independent browser profiles, refresh one and check that the active count stays at two. Close all transfer tabs in one profile. Only that session should become inactive. Reopen the page in that profile before its session cookie expires and check that the same row returns. Check uploads in both launch modes.

**Phase 3 boundary:** The browser supplies its own presence ID. Neither that ID nor the dashboard's display number authorizes a file download. Design pairing and offer authorization before using presence for delivery.

## Phase 3 — Transfer management (next)

- [ ] Make phone-to-laptop uploads explicit: let the user save directly on the host without selecting another receiver. Preserve the existing device-forwarding option.
- [ ] Support laptop-to-phone transfers: drag files onto the dashboard, choose a connected client and notify its open page. The phone downloads accepted files through the browser, not a listening service on iOS.
- [ ] Add accept/reject controls for incoming transfers. Bind offers to the intended session and expire or revoke download access. Never expose arbitrary filesystem paths.
- [ ] Show per-file progress, bytes transferred, speed and estimated time remaining.
- [ ] Maintain transfer history with direction, filename, peer, time and outcome. Distinguish upload completion from delivery confirmation and failure.

**Done when:** A phone and laptop can exchange files both ways without a phone app. Verify exact file contents, duplicate filenames, rejected and expired offers, interrupted transfers and attempts to download another client's offer.

## Design constraints and open decisions

- The current QR contains a URL, not a pairing credential. HTTP is unencrypted. Use trusted networks; decide on pairing, authorization and HTTPS before supporting untrusted networks.
- Keep the browser as the first phone client. Revisit native iOS only if Share Sheet integration or background transfers justify it.
- For incoming offers, consider Server-Sent Events rather than polling. The notification mechanism and history persistence are not yet decided.
- Work in small, independently buildable commits. Verify the affected behavior, push incrementally and update this file when a phase changes.
