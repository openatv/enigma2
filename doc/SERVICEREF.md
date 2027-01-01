# Structure of Service References

```
REFTYPE:FLAGS:STYPE:SID:TSID:ONID:NS:PARENT_SID:PARENT_TSID:UNUSED:PATH:NAME
```

`REFTYPE` and `FLAGS` are decimal numbers, the next eight fields are hexadecimal: `%d:%d:%x:%x:%x:%x:%x:%x:%x:%x:%s:%s`

`PATH` and `NAME` are URL encoded, so a colon in them is written as `%3a`. If a provider is set, it follows the name after a `•`.

Code: class `eServiceReference` in `lib/service/iservice.h` and `lib/service/service.cpp`.

## REFTYPE

| Name | Decimal | Hex | Note |
|---|---|---|---|
| `idInvalid` | -1 | | |
| `idStructure` | 0 | 0x0000 | `service_id == 0` is the root |
| `idDVB` | 1 | 0x0001 | |
| `idFile` | 2 | 0x0002 | |
| `idServiceM2TS` | 3 | 0x0003 | |
| `idServiceIsScrambled` | 256 | 0x0100 | Added to the normal type to mark a scrambled recording |
| `idDVBScrambled` | 257 | 0x0101 | `idDVB + idServiceIsScrambled` |
| `idUser` | 4096 | 0x1000 | |
| `idServiceMP3` | 4097 | 0x1001 | GStreamer, used for streams and media files |
| `idServiceAirPlay` | 4105 | 0x1009 | |
| `idServiceXINE` | 4112 | 0x1010 | |
| `idServiceDAB` | 4115 | 0x1013 | DAB ensemble carried over DVB |
| `idServiceDVD` | 4369 | 0x1111 | |
| `idServiceAzBox` | 4370 | 0x1112 | |
| `idServiceHDMIIn` | 8192 | 0x2000 | |

## FLAGS

| Name | Decimal | Hex | Meaning |
|---|---|---|---|
| `noFlags` | 0 | 0x000 | |
| `isDirectory` | 1 | 0x001 | The user should enter it |
| `mustDescent` | 2 | 0x002 | Cannot be played directly |
| `canDescent` | 4 | 0x004 | Can be entered |
| `flagDirectory` | 7 | 0x007 | `isDirectory`, `mustDescent` and `canDescent` |
| `shouldSort` | 8 | 0x008 | Should be sorted by name, useful for directories |
| `hasSortKey` | 16 | 0x010 | The sort key is in the field `ONID` |
| `sort1` | 32 | 0x020 | The sort key is 1 instead of 0 |
| `isMarker` | 64 | 0x040 | Marker |
| `isGroup` | 128 | 0x080 | Group of alternative services |
| `isNumberedMarker` | 256 | 0x100 | Use with `isMarker` to give the marker a number |
| `isInvisible` | 512 | 0x200 | Hides a service or marker in the list |
| `isIdleFileLink` | 1024 | 0x400 | Only list the file, because reading its metadata would trigger an automount |

## STYPE

The service type from ETSI EN 300 468, table "Service type coding". The names are defined in the class `eServiceReferenceDVB` in `lib/dvb/idvb.h`.

| Name | Hex | Decimal | Meaning |
|---|---|---|---|
| `dTv` | 0x01 | 1 | Digital television, MPEG-2 SD |
| `dRadio` | 0x02 | 2 | Digital radio, MPEG-1 Layer 2 |
| `tText` | 0x03 | 3 | Teletext |
| `nvod` | 0x04 | 4 | NVOD reference service |
| `nvodTs` | 0x05 | 5 | NVOD time-shifted service |
| `mosaic` | 0x06 | 6 | Mosaic |
| `radioFm` | 0x07 | 7 | FM radio |
| `dvbSrm` | 0x08 | 8 | DVB SRM |
| `dRadioAvc` | 0x0A | 10 | Digital radio, advanced codec |
| `mosaicAvc` | 0x0B | 11 | H.264/AVC mosaic |
| `datacast` | 0x0C | 12 | Data broadcast |
| `ci` | 0x0D | 13 | Reserved for Common Interface usage (EN 50221) |
| `rcsMap` | 0x0E | 14 | RCS map (EN 301 790) |
| `rcsFls` | 0x0F | 15 | RCS FLS (EN 301 790) |
| `dvbMhp` | 0x10 | 16 | DVB MHP |
| `mpeg2HdTv` | 0x11 | 17 | MPEG-2 HD television |
| `avcSdTv` | 0x16 | 22 | H.264/AVC SD television |
| `nvodAvcSdTs` | 0x17 | 23 | H.264/AVC SD NVOD time-shifted service |
| `nvodAvcSdRef` | 0x18 | 24 | H.264/AVC SD NVOD reference service |
| `avcHdTv` | 0x19 | 25 | H.264/AVC HD television |
| `nvodAvcHdTs` | 0x1A | 26 | H.264/AVC HD NVOD time-shifted service |
| `nvodAvcHdRef` | 0x1B | 27 | H.264/AVC HD NVOD reference service |
| `avcHdStereo` | 0x1C | 28 | H.264/AVC frame compatible 3D HD television |
| `nvodAvcHdStereoTs` | 0x1D | 29 | H.264/AVC frame compatible 3D HD NVOD time-shifted service |
| `nvodAvcHdStereoRef` | 0x1E | 30 | H.264/AVC frame compatible 3D HD NVOD reference service |
| `nvecTv` | 0x1F | 31 | HEVC television |
| `nvecTv20` | 0x20 | 32 | HEVC UHD television with HDR or a high frame rate (100 or 120 Hz) |
| `user134` | 0x86 | 134 | User defined |
| `user195` | 0xC3 | 195 | User defined |

All other values up to 0x7F and 0xFF are reserved, 0x80 to 0xFE are user defined.

The types 134 and 195 are not explained in the code, but the service lists treat them as television.

If `REFTYPE` is `idDVB` and `FLAGS` contains `isMarker`, this field is the number of the marker. The terrestrial LCN bouquets use type 13 with the flags 832 (`isInvisible`, `isNumberedMarker` and `isMarker`) as a filler for unused numbers.

## DVB fields

| Field | Meaning |
|---|---|
| `SID` | Service ID |
| `TSID` | Transport stream ID |
| `ONID` | Original network ID |
| `NS` | DVB namespace. The upper 16 bits are the orbital position for satellite services. |
| `PARENT_SID` | Service ID of the parent service |
| `PARENT_TSID` | Transport stream ID of the parent service |

## UNUSED

Used by `idServiceMP3` for streams, see `lib/service/servicemp3.cpp`:

| Value | Meaning |
|---|---|
| 0 | No buffering |
| 1 | Buffering |
| 3 | Progressive download and buffering. Progressive download needs buffering, so 2 is not valid. |
| 0x100 | DVB-I hint: DASH stream, can be combined with the values above |
| 0x200 | DVB-I hint: HLS stream, can be combined with the values above |

## PATH

| Service | Content |
|---|---|
| Broadcast service, HDMI input | Empty |
| File | Path of the file |
| Stream | URL |
| Directory in the file system | Path of the directory |
| List of services (`idDVB` with directory flags) | Query, see below |

### Service queries

A query selects the services of a list, for example:

```
1:7:1:0:0:0:0:0:0:0:(type == 1) || (type == 17) || (type == 25) ORDER BY name
1:7:1:0:0:0:0:0:0:0:FROM BOUQUET "userbouquet.favourites.tv" ORDER BY bouquet
```

A query has up to three parts:

| Part | Syntax |
|---|---|
| Filter | `(field operator value)`, several are joined with `&&` or `\|\|` |
| Source | `FROM BOUQUET "filename"`, `FROM SATELLITES` or `FROM PROVIDERS` |
| Sort order | `ORDER BY field` |

The operator is `==` or `!=`. Without `ORDER BY`, the list is sorted by name.

| Field | Value in a filter |
|---|---|
| `name` | Text in quotes, compared with the sort name of the service |
| `provider` | Text in quotes. `"Unknown"` also matches services without a provider. |
| `type` | Decimal service type |
| `satellitePosition` | Decimal orbital position, such as 192 for 19.2° east |
| `channelID` | 16 hexadecimal digits `NNNNNNNNTTTTOOOO`: namespace, transport stream ID and original network ID |
| `flags` | Decimal service flags. Matches if all given flags are set. |
| `bouquet` | Only useful for `ORDER BY` |

If there is more than one comparison, put each one in parentheses. Parentheses cannot be nested.

**The filter is evaluated from right to left. `&&` does not bind stronger than `||`.** For example

```
(type == 1) && (provider == "A") || (type == 2) && (provider == "B")
```

is evaluated as

```
(type == 1) && ((provider == "A") || ((type == 2) && (provider == "B")))
```

Code: `eDVBChannelQuery::compile()` and `parseExpression()` in `lib/dvb/db.cpp`.

## NAME

The name of the service. In a bouquet it replaces the name from the service list. For streams it is the name shown to the user.
