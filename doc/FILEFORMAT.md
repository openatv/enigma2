# Recording File Formats

A recording consists of several files with the same base name:

| File | Content |
|---|---|
| `20140814 2122 - ABC3 - rage.eit` | Event data from the EPG |
| `20140814 2122 - ABC3 - rage.ts` | The recorded transport stream |
| `20140814 2122 - ABC3 - rage.ts.ap` | Access points to seek in the recording |
| `20140814 2122 - ABC3 - rage.ts.cuts` | Cut marks, bookmarks and the last play position |
| `20140814 2122 - ABC3 - rage.ts.meta` | Name, description and other details |
| `20140814 2122 - ABC3 - rage.ts.sc` | Index of the stream structure |

All numbers in the binary files `.ap` and `.cuts` are big endian. PTS values count in units of 1/90000 second.

## .eit

Optional. Contains the event as it is broadcast in the DVB event information table: the event header followed by its descriptors, such as the title and the extended description. `lib/python/Tools/EITFile.py` writes this format.

## .ts

The transport stream packets of the recorded service, including PAT and PMT. There is no private header.

## .ap

Collected while recording. Each entry marks the start of a group of pictures and has 16 bytes:

| Bytes | Type | Content |
|---|---|---|
| 0-7 | 64 bit | Offset from the beginning of the file |
| 8-15 | 64 bit | PTS |

The PTS values are usually the raw values of the stream, so they do not start at zero and can jump. If the first entry has the PTS 0, all entries contain the stream time instead.

Code: `eMPEGStreamInformation` in `lib/dvb/pvrparse.cpp`.

## .cuts

Each entry has 12 bytes:

| Bytes | Type | Content |
|---|---|---|
| 0-7 | 64 bit | PTS |
| 8-11 | 32 bit | Type |

| Type | Meaning |
|---|---|
| 0 | "In" point, playback starts here |
| 1 | "Out" point, playback stops here |
| 2 | Mark |
| 3 | Last play position |
| 4 | Saved last play position |
| 5 | Length of the recording |

Enigma2 ignores entries with a type of 256 or more when it reads the file.

- If there is no "in" point before the first "out" point, playback starts at the beginning.
- If there is no "out" point after the last "in" point, playback continues to the end of the file.

The PTS values start at zero and have no jumps. To get the PTS of the stream, either use the `.ap` file to find the jumps and interpolate between the access points, or add the first PTS of the stream and handle the wraparound.

## .meta

A UTF-8 text file with one value per line. Older files can have fewer lines.

| Line | Content |
|---|---|
| 1 | Service reference of the recorded service, see [SERVICEREF.md](SERVICEREF.md) |
| 2 | Event name |
| 3 | Short description |
| 4 | Start time as UNIX time |
| 5 | Tags, separated by spaces |
| 6 | Length in PTS units |
| 7 | File size when the length was calculated. If it differs from the real file size, the length is outdated. |
| 8 | Cached service data, such as the audio and video PIDs |
| 9 | Packet size of the transport stream, usually 188 |
| 10 | 1 if the recording is scrambled, otherwise 0 |

The service reference contains the service ID, which leads to the PMT and the streams. If that fails, use the first PMT in the stream.

Code: `lib/dvb/metaparser.cpp`.

## .sc

An internal index of the stream structure. The format is not documented and can change.
