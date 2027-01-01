# Virtual Keyboard

Written by IanSav.

The screen `VirtualKeyboard` in `lib/python/Screens/VirtualKeyBoard.py` lets the user enter text with an on-screen keyboard. The number buttons also work, see [NUMERICALTEXTINPUT.md](NUMERICALTEXTINPUT.md).

```python
from Screens.VirtualKeyBoard import VirtualKeyboard

self.session.openWithCallback(self.nameEntered, VirtualKeyboard, title=_("Please enter a name:"), text=self.name)
```

The callback gets the text, or `None` if the user cancels.

The old class `VirtualKeyBoard`, with an upper case B, still exists. It is the same, except that the parameter `visibleWidth` is called `visible_width`.

## Parameters

| Parameter | Meaning |
|---|---|
| `title` | The prompt above the text |
| `windowTitle` | The title of the screen |
| `text` | The text at the start |
| `currPos` | Position of the cursor, by default at the end of the text |
| `allMarked` | If `True`, the whole text is marked |
| `maxSize`, `visibleWidth`, `type` | Passed to `Components.Input` |
| `style` | The text of the GREEN button, see below |

| Style | Enter key |
|---|---|
| `VKB_DONE_ICON`, `VKB_ENTER_ICON`, `VKB_OK_ICON`, `VKB_SAVE_ICON`, `VKB_SEARCH_ICON` | Image |
| `VKB_DONE_TEXT`, `VKB_ENTER_TEXT`, `VKB_OK_TEXT`, `VKB_SAVE_TEXT`, `VKB_SEARCH_TEXT` | Text |

The styles are constants of the class, such as `VirtualKeyboard.VKB_SAVE_ICON`. The default is `VKB_ENTER_ICON`.

## Buttons

| Button | Action |
|---|---|
| OK | Select the key |
| RED, EXIT | Cancel |
| GREEN | Save |
| YELLOW | Shift for the next character only |
| BLUE | Switch to the next shift level |
| TEXT | Select the keyboard layout |
| REWIND, FASTFORWARD | Move the text cursor |
| PREVIOUS, NEXT | Move the text cursor to the start or the end |

The buttons are defined in `keymap.xml` in the contexts `VirtualKeyBoardActions`, `NumberActions` and `TextEditActions`.

## Keyboard layouts

The layouts are in `self.locales` in `__init__()`. Each entry has the locale as the key, and the layout and an optional name as the value:

```python
"de_DE": [self.german, None],
"pl_01": [self.polish(self.german), _("Alternative")],
```

Use the locale of Enigma2 for the main layout of a language, and a number such as `pl_01` for alternatives.

A layout is a list with one entry for each shift level. Each shift level is a list of rows and each row is a list of keys.

- A row has up to 14 keys. Smaller layouts are centered.
- Identical keys next to each other become one wide key.
- An empty text is a key without a function.
- Write characters that are not ASCII as Unicode escapes, such as `"\u00E4"`.
- A longer text, such as `".com"`, is drawn with a smaller font and entered as it is.

If the new layout is similar to an existing one, write a method that copies and changes it, like `self.polish()`.

These keys have a special function: `BACKSPACEICON`, `CAPSLOCKICON`, `CLEARICON`, `DELETEICON`, `ENTERICON`, `EXITICON`, `FIRSTICON`, `LASTICON`, `LEFTICON`, `LOCALEICON`, `RIGHTICON`, `SHIFTICON`, `SPACEICON`, `SPACEICONALT` and `TABICON`. The complete list is in `self.cmds`.

## Skin

Enigma2 looks for the screen `VirtualKeyboard` first and then for `VirtualKeyBoard`. The same is true for the font and the parameters. Use `VirtualKeyboard` in new skins.

### Widgets

| Name | Content |
|---|---|
| `prompt` | The prompt |
| `text` | The text |
| `list` | The keys |
| `mode` | "INS" or "OVR" for insert or overwrite |
| `locale` | The selected layout |
| `language` | The locale at the start |

The buttons are the sources `key_red`, `key_green`, `key_yellow`, `key_blue`, `key_text`, `key_info` and `key_help`. See [BUTTONGUIDE.md](BUTTONGUIDE.md).

### Font and parameters

| Name | Default | Meaning |
|---|---|---|
| Font `VirtualKeyboard` | `Regular`, 28, 45 | Font, size and height of a row. Keys with more than one character use 5/9 of the size. |
| `VirtualKeyboard` | 45, 45 | Width and height of a key. Only used if the images for the key background are missing. Otherwise the size of the images is used. |
| `VirtualKeyboardAlignment` | 0, 0 | Horizontal and vertical alignment in the key, see below |
| `VirtualKeyboardPadding` | 4, 4 | Horizontal and vertical padding in pixels |
| `VirtualKeyboardShiftColors` | white, white, cyan, magenta | Text color for each shift level |

| Value | Horizontal | Vertical |
|---|---|---|
| 0 | Automatic: wide keys at the left and right edge are aligned to that edge, all others are centered | Centered |
| 1 | Left | Top |
| 2 | Centered | Centered |
| 3 | Right | Bottom |

### Drawing without images

With the parameter `VirtualKeyboardNative` set to 1, Enigma2 draws the keys itself and does not load the images.

| Name | Default | Meaning |
|---|---|---|
| Font `VirtualKeyboardIcons` | `enigma2icons` in the size of the key font | Font for the icons |
| `VirtualKeyboardNativeColors` | | Eight colors: background, selected key, border, text, red, green, yellow and blue |
| `VirtualKeyboardNativeGeometry` | 4, 6, 2 | Gap between the keys, corner radius and border width |
| `VirtualKeyboardNativeIcons` | | Character codes of the icons for backspace, delete, enter, exit, first, last, left, locale, right, shift, space, tab and clear. Without an icon, the name of the key is shown. |

### Images

The images are searched in the directory `buttons` of the skin. They need a transparent background, because they are drawn on top of the key background.

| File | Use |
|---|---|
| `vkey_bg_l.png`, `vkey_bg_m.png`, `vkey_bg_r.png` | Key background: left, middle and right part |
| `vkey_sel_*.png` | Selected key, the same three parts |
| `vkey_red_*.png`, `vkey_green_*.png`, `vkey_yellow_*.png`, `vkey_blue_*.png` | Highlights for the keys of the color buttons, the same three parts |
| `vkey_backspace.png`, `vkey_clear.png`, `vkey_delete.png`, `vkey_enter.png`, `vkey_exit.png`, `vkey_first.png`, `vkey_last.png`, `vkey_left.png`, `vkey_locale.png`, `vkey_right.png`, `vkey_shift.png`, `vkey_space.png`, `vkey_space_alt.png`, `vkey_tab.png` | Icons |
| `vkey_shift0.png` to `vkey_shift3.png` | Caps lock icon for each shift level |

### Example

The list must be at least as wide as 14 keys, here 14 x 45 = 630 pixels. For a Full HD skin with keys of 68 pixels it is 952 pixels.

```xml
<fonts>
	<alias name="VirtualKeyboard" font="Regular" size="28" height="45" />
</fonts>

<parameters>
	<parameter name="VirtualKeyboard" value="45,45" />
	<parameter name="VirtualKeyboardAlignment" value="0,0" />
	<parameter name="VirtualKeyboardPadding" value="4,4" />
	<parameter name="VirtualKeyboardShiftColors" value="#00FFFFFF,#00FFFFFF,#0000FFFF,#00FF00FF" />
</parameters>

<screen name="VirtualKeyboard" title="Virtual Keyboard" position="center,center" size="660,375" zPosition="99">
	<widget name="prompt" position="15,10" size="630,25" font="Regular;20" noWrap="1" transparent="1" />
	<ePixmap pixmap="buttons/vkey_text.png" position="10,35" size="640,50" alphaTest="blend" zPosition="-4" />
	<widget name="text" position="15,35" size="630,46" font="Regular;40" horizontalAlignment="right" noWrap="1" transparent="1" />
	<widget name="list" position="15,100" size="630,225" selectionDisabled="1" transparent="1" />
	<widget name="locale" position="15,340" size="570,25" font="Regular;20" transparent="1" />
	<widget name="mode" position="585,340" size="60,25" font="Regular;20" horizontalAlignment="right" transparent="1" verticalAlignment="center" />
</screen>
```
