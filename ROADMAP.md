# WiFi Transfer roadmap

**Next: Phase 2 — client management.** Phase 1 is on `main`. Keep this checklist current as features land. See [Build & Run](README.md#build--run) for setup.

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

## Phase 2 — Client management (next)

**First change:** Give each browser session an ID and track when it was last seen. A page visit is not an ongoing connection. One phone can open several HTTP connections, and a device discovered by mDNS or ARP may never visit the page.

- [ ] Add a browser heartbeat in `frontend/index.html` and handle `POST /heartbeat` in `src/server.cpp` before multipart upload handling.
- [ ] Track active browser sessions separately from the discovered forwarding destinations in `SharedState::devices`. Reuse the session ID across refreshes and deduplicate repeated heartbeats.
- [ ] Record IP address, first connection time, last activity and a best-effort device/browser label. Do not treat an IP address or browser label as identity.
- [ ] Expire stale sessions. Start with a heartbeat every 5 seconds and a 15-second inactivity timeout. Use a monotonic clock for expiry. An iPhone may suspend background tabs, so describe missed heartbeats as inactivity rather than proof of disconnection.
- [ ] Emit join, inactive and return events. Show the active count, client list and timestamps in the dashboard without logging every heartbeat.

**Done when:** Two browsers appear independently. Refreshing a page or fetching CSS does not add a client. Closing or suspending one browser marks only that session inactive; returning restores it without a duplicate. Uploads still work in both launch modes.

## Phase 3 — Transfer management (planned)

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
