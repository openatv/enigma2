# POWER Button and Discrete Power Codes

The IR codes of all buttons of the Beyonwiz remote controls are listed in `REMOTE_CODES`.

## POWER button

The user selects the action for a short and a long press of `KEY_POWER`:

| Setting | Default |
|---|---|
| `config.usage.on_short_powerpress` | `standby` |
| `config.usage.on_long_powerpress` | `show_menu` |

| Value | Action |
|---|---|
| `show_menu` | Show the shutdown menu |
| `shutdown` | Deep standby. If a recording is running or about to start, the receiver goes to standby and shuts down after the recording. |
| `standby` | Standby |
| `standby_noTVshutdown` | Standby without turning off the TV over HDMI-CEC. A long press in standby turns off the TV. |
| `sleeptimer` | Open the sleep timer |
| `schedulerStandby` | Scheduler standby |
| `schedulerDeepStandby` | Scheduler deep standby |

In standby, POWER wakes the receiver.

Code: class `PowerKey` in `lib/python/StartEnigma.py` and `lib/python/Screens/Standby.py`, settings in `lib/python/Components/UsageConfig.py`.

## Discrete codes

The Beyonwiz remote controls can also send separate codes to turn the receiver off, send it to standby and wake it:

| Button | Key | Decimal | Hex |
|---|---|---|---|
| Power | `KEY_POWER` | 116 | 0x074 |
| Power off | `KEY_POWER2` | 356 | 0x164 |
| Wake from standby | `KEY_WAKEUP` | 143 | 0x08F |
| Standby | `KEY_SUSPEND` | 205 | 0x0CD |

The names are defined in `lib/python/keyids.py`, but the default `keymap.xml` does not assign an action to `KEY_POWER2`, `KEY_WAKEUP` and `KEY_SUSPEND`. Some receivers turn `KEY_POWER2` into `KEY_WWW` in `lib/driver/rcinput.cpp`.

### IR codes

| Remote control | Vendor | POWER | POWER2 | WAKEUP | SUSPEND |
|---|---|---|---|---|---|
| Beyonwiz T3 | 0xABCD | 0x0A | 0xFC | 0xFB | 0xFA |
| Beyonwiz T3 alternate | 0xAE97 | 0x0A | 0xFC | 0xFB | 0xFA |
| Beyonwiz | 0x02F2 | 0x3C | 0xFC | 0xFB | 0xFA |
| Beyonwiz | 0x02F3 | 0x3C | 0xFC | 0xFB | 0xFA |
| Beyonwiz | 0x02F4 | 0x3C | 0xFC | 0xFB | 0xFA |
| HDx | 0x0933 | 0x17 | 0xFC | 0xFB | 0xFA |
