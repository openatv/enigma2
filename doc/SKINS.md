# Enigma2 Skins

A skin is one XML file or a set of XML files. Look at existing skins to see how they are built.

| Topic | Document |
|---|---|
| All attributes | [SKINATTRIBUTES.md](SKINATTRIBUTES.md), German: [SKINATTRIBUTES_DE.md](SKINATTRIBUTES_DE.md) |
| Examples | [SKIN_SAMPLES.md](SKIN_SAMPLES.md) |
| Widgets with previews | [SKIN_WIDGETS.html](SKIN_WIDGETS.html), open it in a browser |
| Window style | [SKIN_WINDOWSTYLE.md](SKIN_WINDOWSTYLE.md) |
| Channel selection | [SKIN_CHANNELSELECTION.md](SKIN_CHANNELSELECTION.md) |
| Movie list | [movie-list-styles.md](movie-list-styles.md) |
| Icons in dialogs and lists | [skin-dialog-icons.md](skin-dialog-icons.md), [skin-list-icons.md](skin-list-icons.md) |
| Sources, converters and renderers | [SOURCES.md](SOURCES.md) |
| Color and action buttons | [BUTTONGUIDE.md](BUTTONGUIDE.md) |
| Search order for files | [RESOLVEFILENAME.md](RESOLVEFILENAME.md) |

## Main elements

| Element | Content |
|---|---|
| `<include>` | Loads another XML file |
| `<colors>` | Names for colors |
| `<fonts>` | Font files and aliases |
| `<parameters>` | Values for special widgets |
| `<windowstyle>` | Default colors, title, borders and other settings of all screens |
| `<screens>`, `<screen>` | The screens and their widgets |
| `<menus>`, `<setups>` | Images for menus and setup screens |

## Colors

A color is either a name from `<colors>` or a value in the form `#RRGGBB` or `#AARRGGBB`.

`AA` is the transparency: `00` is fully opaque and `FF` is fully transparent. This is the opposite of most graphics programs.

## Images

Supported formats are PNG, JPG, GIF, WebP and SVG. Use PNG or SVG for images with transparency. SVG images need more CPU time to load.

Write the file name without a directory of the receiver, such as `buttons/red.png`. Enigma2 looks for it in the directories of the GUI skin first and then in those of the display skin. Start the name with `~/` to use only the directory of the skin itself.

Do not use absolute paths. They only work on one receiver.

Everything after a `#` in the name of an image is ignored.

### Transparency of images

The attribute `alphaTest` sets how an image is drawn on its background:

| Value | Meaning |
|---|---|
| `off` | The image replaces the background |
| `on` | A pixel is either fully visible or fully transparent |
| `blend` | The image is mixed with the background. Use this for soft edges and shadows. |

`on` is faster, but leaves hard edges.

Images with a palette of up to 256 colors need less memory. You can create them with `pngquant`.

## Displays

The front display has its own skin, which the user selects separately. Its files are located in `/usr/share/enigma2/display/`. The displays differ in size, color depth and shape, so there are separate skins for each size.

A screen can have a summary, which is the matching screen for the display. Many summaries contain a built-in skin, and a display skin can replace it with a screen of the same name.

Many small displays only show black and white. Use strong contrast and no fine details.
