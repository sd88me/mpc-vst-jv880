# JV-880 2.0.7

**Fixes exports and project previews that played sharp: they now play at the right pitch.**

- An export or project preview can run at a different sample rate from live playback. JV-880 ignored that rate, so the whole plugin came out sharp. It now follows it.
- Live playback, bounce and resample are unchanged.
- Checked with offline tests only: this fix has not yet been confirmed on an MPC. If an export still sounds off, please say so on [issue 26](https://github.com/sd88me/mpc-vst-jv880/issues/26).

Same sound, parameters and ID. Your ROMs, expansion cards and favourites are kept when you update.
