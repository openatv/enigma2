# Sources, Converters and Renderers

A skin shows dynamic data with a chain of three parts:

```
Source -> Converter -> Renderer
```

| Part | Task | Example |
|---|---|---|
| Source | Provides the data | `session.CurrentService`, the current service |
| Converter | Extracts or changes a value | `ServiceName`, the name of the service |
| Renderer | Draws the value on the screen | `Label`, a text |

```xml
<widget source="session.CurrentService" render="Label" position="69,25" size="427,26" font="Regular;22">
	<convert type="ServiceName">Name</convert>
</widget>
```

You can use several converters in a row. Each one uses the output of the previous one. The parts must fit together: a `Label` needs a text and a `Progress` needs a number.

[SKIN_SAMPLES.md](SKIN_SAMPLES.md) has more examples.

## Sources

A screen can only use its own sources and the global ones. The global sources are defined in `lib/python/Screens/SessionGlobals.py` and need the prefix `session.`:

| Source | Content |
|---|---|
| `session.CurrentService` | The current service |
| `session.CurrentTime` | The current time |
| `session.Event_Now` | The current event |
| `session.Event_Next` | The next event |
| `session.FrontendStatus` | Signal values of the tuner |
| `session.FrontendInfo` | The tuner in use |
| `session.TunerInfo` | All tuners |
| `session.RecordState` | Recording state |
| `session.Standby` | Standby state |
| `session.VideoPicture` | The video picture |

The InfoBar also has the sources `RecordingPossible` and `ExtensionsAvailable`.

Other sources are in `lib/python/Components/Sources`.

## Converters

The converters are in `lib/python/Components/Converter`. This is a selection with the most important arguments.

| Converter | Arguments |
|---|---|
| `ClockToText` | `Default`, `WithSeconds`, `InMinutes`, `Date`, `ShortDate`, `FullDate`, `AsLength`, `Format:<strftime format>` and more |
| `ConditionalShowHide` | Empty, `Invert`, `Blink` or a number for the blink time in milliseconds. Shows the widget only if the source is true. |
| `EventName` | `Name`, `Description`, `ExtendedDescription`, `Genre`, `Rating`, `NextName` and more |
| `EventTime` | `StartTime`, `EndTime`, `Duration`, `Elapsed`, `Remaining`, `Progress` and more |
| `FrontendInfo` | `BER`, `SNR`, `SNRdB`, `AGC`, `LOCK`, `NUMBER`, `TYPE`, `TUNERS` and more |
| `RemainingToText` | `Default`, `NoSeconds`, `InSeconds`, `WithSeconds`, `OnlyMinute`, `Percentage` and more |
| `ServiceInfo` | `HasTeletext`, `HasHBBTV`, `IsCrypted`, `IsMultichannel`, `IsWidescreen`, `IsHD`, `Is4K`, `IsHDR`, `SubservicesAvailable`, `SubtitlesAvailable`, `VideoWidth`, `VideoHeight` and more |
| `ServiceName` | `Name`, `NameOnly`, `NameAndEvent`, `Number`, `Provider`, `Reference`, `OrbitalPosition`, `TransponderInfo` and more |
| `ServicePosition` | `Length`, `Position`, `Remaining`, `EndTime`, `Gauge`, `Summary` and more |
| `StringList` | None. Turns a list into the content of a `Listbox`. |
| `TemplatedMultiContent` | A template for the entries of a `Listbox` |

## Renderers

The renderers are in `lib/python/Components/Renderer`. The most important ones are:

| Renderer | Shows |
|---|---|
| `Label` | Text |
| `FixedLabel` | A fixed text, often used with `ConditionalShowHide` |
| `RunningText` | Text that scrolls if it is too long |
| `Pixmap` | An image, often used with `ConditionalShowHide` |
| `Picon` | The picon of the service |
| `Progress` | A progress bar |
| `PositionGauge` | The position in a recording |
| `Listbox` | A list |
| `Pig` | The video picture |

## Examples

Show an image if the service has subservices:

```xml
<widget source="session.CurrentService" render="Pixmap" pixmap="button_green.png" position="320,132" size="27,12">
	<convert type="ServiceInfo">SubservicesAvailable</convert>
	<convert type="ConditionalShowHide" />
</widget>
```

Show the position in the recording:

```xml
<widget source="session.CurrentService" render="PositionGauge" pointer="position_pointer.png:3,5" position="247,60" size="225,20" zPosition="2">
	<convert type="ServicePosition">Gauge</convert>
</widget>
```

Show the start time of the current event:

```xml
<widget source="session.Event_Now" render="Label" position="210,68" size="60,22" font="Regular;20">
	<convert type="EventTime">StartTime</convert>
	<convert type="ClockToText">Default</convert>
</widget>
```
