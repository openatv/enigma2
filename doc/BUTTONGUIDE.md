# Color and Action Buttons in Code and Skins

Written by IanSav.

If all screens and skins use the same names for the buttons, they work together without changes.

## Names

The name of a button is its name in `lib/python/keyids.py` in lower case:

| Button | Name |
|---|---|
| RED, GREEN, YELLOW, BLUE | `key_red`, `key_green`, `key_yellow`, `key_blue` |
| MENU, INFO, TEXT, HELP | `key_menu`, `key_info`, `key_text`, `key_help` |

If a screen is opened with `enableHelp=True`, `Screen` creates `key_help` itself.

## Code

```python
from Components.Sources.StaticText import StaticText

self["key_red"] = StaticText(_("Cancel"))
self["key_menu"] = StaticText(_("MENU"))
```

Keep the text short. Change it with `setText()`:

```python
self["key_red"].setText(_("Close"))
```

An empty text hides the button:

```python
self["key_red"].setText("")
```

Never translate an empty text. `_("")` returns the header of the translation file.

## Skin

This shows a color button with an image and a text:

```xml
<screen name="TemplateButtonRed">
	<widget source="key_red" render="Pixmap" pixmap="buttons/button_red.png" position="10,10" size="200,30" alphaTest="blend" conditional="key_red" transparent="1">
		<convert type="ConditionalShowHide" />
	</widget>
	<widget source="key_red" render="Label" position="10,10" size="200,30" backgroundColor="ButtonRed" conditional="key_red" font="ButtonFont;20" foregroundColor="ButtonText" horizontalAlignment="center" transparent="1" verticalAlignment="center" zPosition="+1" />
</screen>
```

- `conditional="key_red"` leaves out the widget if the screen has no `key_red`.
- `ConditionalShowHide` hides the widget while the text is empty.
- The image is optional. You can use a background color with `ConditionalShowHide` on the label instead.

An action button can be an image, as above, or a text:

```xml
<screen name="TemplateButtonMenu">
	<widget source="key_menu" render="Label" position="0,0" size="50,30" backgroundColor="ButtonBackground" conditional="key_menu" font="ButtonFont;20" foregroundColor="ButtonText" horizontalAlignment="center" verticalAlignment="center">
		<convert type="ConditionalShowHide" />
	</widget>
</screen>
```

The colors and the font in these examples must be defined in the skin.

## Older code

Some screens and plugins still create the buttons with `Button()` or `Label()` instead of `StaticText()`. These need `name=` instead of `source=` in the skin. To support both, define each widget twice and select the right one with `objectTypes`:

```xml
<widget name="key_red" position="10,10" size="200,30" objectTypes="key_red,Button,Label" font="ButtonFont;20" />
<widget source="key_red" render="Label" position="10,10" size="200,30" objectTypes="key_red,StaticText" font="ButtonFont;20" />
```

`objectTypes` is a comma-separated list without spaces. The first value is the name of the element, the others are the allowed classes. The widget is left out if the screen has no such element or if its class is not in the list. With only a name and no class, `objectTypes` has no effect; use `conditional` instead.

New code should always use `StaticText()`.
