# JV-880 2.0.6

**Fixes a freeze: MPC could lock up when you added a JV-880 track, or loaded a project that uses it.**

- JV-880 told MPC about all of its roughly 600 settings at once when it loaded, sometimes twice, which could fill MPC's message queue and stop it. It now sends only the settings MPC does not have yet, and spreads out the rest.
- All JV-880 tracks in a project share the same limit, so several of them load safely together.
- Taps, page changes and patch buttons answer at once, as before.

Same sound, parameters and ID. Your ROMs, expansion cards and favourites are kept when you update.
