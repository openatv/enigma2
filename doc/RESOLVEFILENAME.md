# Path Resolution with resolveFilename()

`resolveFilename(scope, base="", path_prefix=None)` in `lib/python/Tools/Directories.py` turns a file name and a scope into a full path.

```python
from Tools.Directories import SCOPE_GUISKIN, resolveFilename

path = resolveFilename(SCOPE_GUISKIN, "buttons/red.png")
```

## Rules for all scopes

1. `~/` at the start of `base` is replaced by `path_prefix`. While a skin is loaded, this is the directory of the skin or the `skin_path` of the screen. Without a `path_prefix`, a warning is logged and the `~/` stays in the path.
2. An absolute path is returned without a search.
3. An unknown scope logs an error and returns `None`.
4. Anything after the first `:` in `base` is ignored for the search and added again to the result.
5. If the result is a directory, it ends with `/`.

For the scopes with a search list below, the first existing file wins. If no file exists, `base` is returned without a directory, so check the result before you use it. Directories that do not exist are left out of the search list.

`<skin>` is the directory of the selected GUI skin (`config.skin.primary_skin`) and `<display>` the directory of the selected display skin (`config.skin.display_skin`).

### SCOPE_GUISKIN

1. `/etc/enigma2/<skin>/`
2. `/etc/enigma2/skin_common/`
3. `/etc/enigma2/`, only for `.xml` files
4. `/usr/share/enigma2/<skin>/`
5. `/usr/share/enigma2/skin_fallback_<height>/`, where `<height>` is the height of the GUI, such as 1080
6. `/usr/share/enigma2/skin_default/`
7. `/usr/share/enigma2/`, deprecated

With an empty `base` the result is the directory of the current skin.

### SCOPE_LCDSKIN

1. `/etc/enigma2/display/<display>/`
2. `/etc/enigma2/display/skin_common/`
3. `/usr/share/enigma2/display/<display>/`
4. `/usr/share/enigma2/display/skin_fallback_<height>/`, where `<height>` is the height of the display
5. `/usr/share/enigma2/display/skin_default/`
6. `/usr/share/enigma2/display/`, deprecated

### SCOPE_FONTS

1. `/etc/enigma2/fonts/`
2. `/etc/enigma2/<skin>/fonts/` and `/etc/enigma2/<skin>/`
3. `/etc/enigma2/display/<display>/fonts/` and `/etc/enigma2/display/<display>/`
4. `/etc/enigma2/skin_common/fonts/` and `/etc/enigma2/skin_common/`
5. `/usr/share/enigma2/<skin>/fonts/` and `/usr/share/enigma2/<skin>/`
6. `/usr/share/enigma2/skin_default/fonts/` and `/usr/share/enigma2/skin_default/`
7. `/usr/share/enigma2/display/<display>/fonts/` and `/usr/share/enigma2/display/<display>/`
8. `/usr/share/enigma2/display/skin_default/fonts/` and `/usr/share/enigma2/display/skin_default/`
9. `/usr/share/fonts/`

### Plugin scopes

| Scope | Result |
|---|---|
| `SCOPE_PLUGINS` | `base` below the `Plugins` directory |
| `SCOPE_PLUGIN` | The same, but only if the file exists. Otherwise `base` is returned. |
| `SCOPE_PLUGIN_ABSOLUTE` | `base` in the directory of the plugin that calls the function |
| `SCOPE_PLUGIN_RELATIVE` | The same, but relative to the `Plugins` directory |

The last two only work in code that is located in a plugin.

### All other scopes

`base` is added to the directory of the scope.

## Scopes

| Scope | Directory | Created if missing |
|---|---|---|
| `SCOPE_HOME` | Empty, currently not used | No |
| `SCOPE_LANGUAGE` | `/usr/share/enigma2/po/` | No |
| `SCOPE_KEYMAPS` | `/usr/share/keymaps/` | Yes |
| `SCOPE_METADIR` | `/usr/share/meta/` | Yes |
| `SCOPE_SKINS` | `/usr/share/enigma2/` | No |
| `SCOPE_GUISKIN` | `/usr/share/enigma2/`, see above | No |
| `SCOPE_LCDSKIN` | `/usr/share/enigma2/display/`, see above | No |
| `SCOPE_FONTS` | `/usr/share/fonts/`, see above | No |
| `SCOPE_PLUGINS` | `/usr/lib/enigma2/python/Plugins/` | Yes |
| `SCOPE_PLUGIN` | `/usr/lib/enigma2/python/Plugins/` | Yes |
| `SCOPE_PLUGIN_ABSOLUTE` | `/usr/lib/enigma2/python/Plugins/` | No |
| `SCOPE_PLUGIN_RELATIVE` | `/usr/lib/enigma2/python/Plugins/` | No |
| `SCOPE_SYSETC` | `/etc/` | No |
| `SCOPE_TRANSPONDERDATA` | `/etc/` | No |
| `SCOPE_CONFIG` | `/etc/enigma2/` | Yes |
| `SCOPE_PLAYLIST` | `/etc/enigma2/playlist/` | Yes |
| `SCOPE_MEDIA` | `/media/` | No |
| `SCOPE_HDD` | `/media/hdd/movie/` | No |
| `SCOPE_TIMESHIFT` | `/media/hdd/timeshift/` | No |
| `SCOPE_DEFAULTDIR` | `/usr/share/enigma2/defaults/` | Yes |
| `SCOPE_LIBDIR` | `/usr/lib/` | No |
| `SCOPE_HARDWARE` | `/usr/share/enigma2/hardware/` | Yes |

Only the directory of the scope itself is created, not the subdirectories in `base`. The paths can differ, because they come from the build configuration.

## Deprecated names

Do not use these names in new code:

| Deprecated | Use |
|---|---|
| `SCOPE_ACTIVE_SKIN`, `SCOPE_CURRENT_SKIN` | `SCOPE_GUISKIN` |
| `SCOPE_ACTIVE_LCDSKIN`, `SCOPE_CURRENT_LCDSKIN` | `SCOPE_LCDSKIN` |
| `SCOPE_CURRENT_PLUGIN` | `SCOPE_PLUGIN` |
| `SCOPE_SKIN`, `SCOPE_SKIN_IMAGE` | `SCOPE_SKINS` |
| `SCOPE_USERETC` | `SCOPE_HOME` |
