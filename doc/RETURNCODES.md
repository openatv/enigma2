# Enigma2 Exit Codes

Enigma2 ends with one of these codes. The start script `tools/enigma2.sh.in` reads the code and decides what happens next. The constants are defined in `lib/python/Screens/Standby.py`.

| Code | Constant | Action of the start script |
|---|---|---|
| 1 | `QUIT_SHUTDOWN` | Deep standby |
| 2 | `QUIT_REBOOT` | Reboot the receiver |
| 3 | `QUIT_RESTART` | Restart Enigma2 |
| 4 | `QUIT_UPGRADE_FP` | Upgrade the front panel processor with `fpupgrade`, then reboot |
| 5 | `QUIT_ERROR_RESTART` | Restart Enigma2 after an error in `StartEnigma.py` |
| 6 | `QUIT_DEBUG_RESTART` | Restart Enigma2, not handled separately |
| 15 | `QUIT_KODI` | Run Kodi, then restart Enigma2 |
| 16 | `QUIT_MAINT` | Reboot into recovery mode |
| 17 | `QUIT_RETROGAMING` | Run RetroGaming, then restart Enigma2 |
| 42 | `QUIT_UPGRADE_PROGRAM` | Not handled separately |
| 43 | `QUIT_IMAGE_RESTORE` | Switch to runlevel 1 to flash an image |
| 44 | `QUIT_UPGRADE_FRONTPANEL` | Upgrade the front panel with the `MICOMUpgrade` plugin, then wait until the user turns the receiver off |
| 45 | `QUIT_WOLSHUTDOWN` | Run `gigablue_wol` |
| above 128 | | Enigma2 was ended by a signal. The signal number is the code minus 128. |

To end Enigma2 from Python, open `TryQuitMainloop` with one of the constants. It warns the user about running recordings and jobs first.

```python
from Screens.Standby import QUIT_RESTART, TryQuitMainloop

self.session.open(TryQuitMainloop, QUIT_RESTART)
```
