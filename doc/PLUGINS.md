# Enigma2 Plugins

Plugins are written in Python. A plugin is a directory with a file `plugin.py` below `lib/python/Plugins` in one of these categories:

| Category | Content |
|---|---|
| `Extensions` | Extensions of the user interface |
| `SystemPlugins` | Plugins for hardware and system settings |

For the code style see [ENIGMA_CODE_STYLE.md](ENIGMA_CODE_STYLE.md). It also shows how to translate a plugin.

## A simple plugin

`Plugins/Extensions/OurSmallTest/plugin.py`:

```python
from Plugins.Plugin import PluginDescriptor
from Screens.MessageBox import MessageBox


def main(session, **kwargs):
	session.open(MessageBox, _("Hello world!"), MessageBox.TYPE_INFO)


def Plugins(**kwargs):
	return PluginDescriptor(
		name=_("Our Small Test"),
		description=_("Plugin to test some capabilities"),
		where=PluginDescriptor.WHERE_PLUGINMENU,
		fnc=main
	)
```

Also create an empty `__init__.py` in the same directory.

Enigma2 calls `Plugins()` for every plugin. It returns one `PluginDescriptor` or a list of them. `fnc` is called when the user starts the plugin. Use `session` to open screens.

Always accept `**kwargs`, because Enigma2 can pass more arguments in the future.

After you copy the plugin to the receiver, restart the user interface. The plugin is then listed in the plugin browser.

## PluginDescriptor

| Parameter | Meaning |
|---|---|
| `name` | Name of the plugin |
| `description` | Short description |
| `where` | Where the plugin is listed or called, one value or a list |
| `icon` | File name of an image in the directory of the plugin, or a loaded pixmap |
| `fnc` | Function that is called |
| `wakeupfnc` | Function that returns the next time when the receiver must wake up for the plugin |
| `needsRestart` | If `True`, the plugin needs a restart of the user interface after the installation |
| `internal` | If `True`, the entry stays when the plugin list is read again. For entries that Enigma2 adds itself. |
| `weight` | Position in lists, lower values come first |
| `serviceFilter` | Only for `WHERE_CHANNEL_CONTEXT_MENU`, decides if the entry is shown for a service |

## Where a plugin is used

The arguments of `fnc` depend on `where`. Do not combine values with different arguments in one descriptor. Return a list of descriptors instead. All values are in `lib/python/Plugins/Plugin.py`.

| Value | Arguments of `fnc` | Use |
|---|---|---|
| `WHERE_PLUGINMENU` | `session` | Plugin browser |
| `WHERE_EXTENSIONSMENU` | `session` | Extensions menu |
| `WHERE_MENU` | `menuid` | Any menu, including the main menu. Returns a list of tuples with name, function, entry ID and weight. |
| `WHERE_MOVIELIST` | `session`, `service` | Menu of the movie list |
| `WHERE_CHANNEL_CONTEXT_MENU` | `session`, `service` | Menu of the channel list |
| `WHERE_EVENTINFO` | `session` | Long press of INFO |
| `WHERE_AUDIOMENU` | `session` | Audio menu |
| `WHERE_TELETEXT` | `session`, `service` | Teletext |
| `WHERE_BUTTONSETUP` | `session` | Can be assigned to a button |
| `WHERE_WIZARD` | | `fnc` is a tuple with the priority and the class of the screen |
| `WHERE_AUTOSTART` | `reason` | Start and end of Enigma2 |
| `WHERE_SESSIONSTART` | `reason`, `session` | Start of the session |
| `WHERE_INFOBARLOADED` | `reason`, `session`, `instance`, `type` | The InfoBar is loaded |
| `WHERE_SKINCHANGE` | `session` | The GUI skin was changed |
| `WHERE_PLAYSERVICE` | | Can change the service reference before playback |
| `WHERE_FILESCAN` | | Returns a list of scanners for files on a storage device |
| `WHERE_NETWORKSETUP`, `WHERE_NETWORKMOUNTS` | `iface` | Network settings. Returns `None` or a function for the setup. |
| `WHERE_NETWORKCONFIG_READ` | `reason` | The network settings are being reloaded (`False`) or were read (`True`) |
| `WHERE_SOFTWAREMANAGER` | | Software manager |

## Screens and skins

Include a skin in the class of your screen, so that it works with every GUI skin:

```python
class OurSmallTestScreen(Screen):
	skin = """
	<screen name="OurSmallTestScreen" position="center,center" size="600,400" resolution="1280,720">
		...
	</screen>"""

	def __init__(self, session):
		Screen.__init__(self, session, enableHelp=True)
```

A GUI skin can replace it with a screen of the same name. Use a unique name, for example with the name of the plugin as the prefix. A name like `TheScreen` can conflict with other plugins.

See [BUTTONGUIDE.md](BUTTONGUIDE.md) for the color buttons and [SKINS.md](SKINS.md) for skins in general.

## Start and end of Enigma2

```python
def autostart(reason, **kwargs):
	if reason == PluginDescriptor.REASON_START:
		print("[OurSmallTest] Start.")
	elif reason == PluginDescriptor.REASON_STOP:
		print("[OurSmallTest] Stop.")


def Plugins(**kwargs):
	return PluginDescriptor(where=PluginDescriptor.WHERE_AUTOSTART, fnc=autostart)
```

`WHERE_AUTOSTART` is called before there is a session. Use `WHERE_SESSIONSTART` if you need one.

A plugin that does something automatically must have a setting for it, and the setting must be off by default.

## Settings

Put all settings of the plugin below `config.plugins.<PluginName>`:

```python
from Components.config import ConfigSubsection, ConfigYesNo, config

config.plugins.OurSmallTest = ConfigSubsection()
config.plugins.OurSmallTest.enabled = ConfigYesNo(default=False)
```

See the section "Setup screens" in [ENIGMA_CODE_STYLE.md](ENIGMA_CODE_STYLE.md) for a screen to change them.

## Dependencies

Avoid dependencies on other plugins, or make them optional. If the plugin needs another one, list it in the package.

## Name of a plugin

- Starts with an upper case letter
- Is unique in all categories
- Is not a generic word
- Can be understood by English speakers, unless the plugin is only for one region
- Does not start with "Dream" and does not end with "Plugin"

The user must not rename the directory of the plugin.
