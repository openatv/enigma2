from datetime import datetime
from os import remove, statvfs
from os.path import exists, isfile, join as pathjoin
from struct import pack
from sys import maxsize
from time import monotonic, sleep, time

from enigma import eActionMap, eHdmiCEC, eTimer

from Components.config import ConfigSelection, ConfigSubsection, ConfigText, ConfigYesNo, NoSave, config
from Components.Console import Console
import Screens.Standby
from Tools.Directories import fileExists, fileReadLine, pathExists

config.hdmicec = ConfigSubsection()
config.hdmicec.enabled = ConfigYesNo(default=True)  # Pushed to eHdmiCEC in hdmi_cec.cpp
config.hdmicec.control_tv_standby = ConfigYesNo(default=True)
config.hdmicec.control_tv_wakeup = ConfigYesNo(default=True)
config.hdmicec.report_active_source = ConfigYesNo(default=True)
config.hdmicec.force_tv_input = ConfigYesNo(default=True)
config.hdmicec.report_active_menu = ConfigYesNo(default=True)  # Pushed to eHdmiCEC in hdmi_cec.cpp
choicelist = [
	("disabled", _("Disabled")),
	("standby", _("Standby")),
	("deepstandby", _("Deep Standby"))
]
config.hdmicec.handle_tv_standby = ConfigSelection(default="standby", choices=choicelist)
config.hdmicec.handle_tv_input = ConfigSelection(default="disabled", choices=choicelist)
config.hdmicec.handle_tv_wakeup = ConfigSelection(default="streamrequest", choices={
	"disabled": _("Disabled"),
	"wakeup": _("Wake up"),
	"tvreportphysicaladdress": _("TV physical address report"),
	"routingrequest": _("Routing request"),
	"sourcerequest": _("Source request"),
	"streamrequest": _("Stream request"),
	"osdnamerequest": _("OSD name request"),
	"activity": _("Any activity"),
})
config.hdmicec.fixed_physical_address = ConfigText(default="0.0.0.0")
config.hdmicec.volume_forwarding = ConfigYesNo(default=False)
config.hdmicec.control_receiver_wakeup = ConfigYesNo(default=True)
config.hdmicec.control_receiver_standby = ConfigYesNo(default=True)
config.hdmicec.handle_deepstandby_events = ConfigYesNo(default=True)
config.hdmicec.preemphasis = ConfigYesNo(default=False)
choicelist = []
for i in (10, 50, 100, 150, 250, 500, 750, 1000):
	choicelist.append((i, _("%d ms") % i))
config.hdmicec.minimum_send_interval = ConfigSelection(default=0, choices=[(0, _("Disabled"))] + choicelist)
choicelist = []
for i in list(range(1, 6)):
	choicelist.append((i, _("%d times") % i))
config.hdmicec.messages_repeat = ConfigSelection(default=0, choices=[(0, _("Disabled"))] + choicelist)
config.hdmicec.messages_repeat_standby = ConfigYesNo(default=False)
choicelist = []
for i in (500, 1000, 2000, 3000, 4000, 5000):
	choicelist.append((i, _("%d ms") % i))
config.hdmicec.messages_repeat_slowdown = ConfigSelection(default=1000, choices=[(0, _("None"))] + choicelist)
choicelist = []
for i in (5, 10, 30, 60, 120, 300, 600, 900, 1800, 3600):
	if i / 60 < 1:
		choicelist.append((i, ngettext("%d Second", "%d Seconds", i) % i))
	else:
		choicelist.append((i, ngettext("%d Minute", "%d Minutes", i // 60) % (i // 60)))
config.hdmicec.handle_tv_delaytime = ConfigSelection(default=0, choices=[(0, _("None"))] + choicelist)
config.hdmicec.deepstandby_waitfortimesync = ConfigYesNo(default=True)
config.hdmicec.tv_wakeup_zaptimer = ConfigYesNo(default=True)
config.hdmicec.tv_wakeup_zapandrecordtimer = ConfigYesNo(default=True)
config.hdmicec.tv_wakeup_wakeuppowertimer = ConfigYesNo(default=True)
config.hdmicec.tv_standby_notinputactive = ConfigYesNo(default=True)
config.hdmicec.check_tv_state = ConfigYesNo(default=False)
config.hdmicec.workaround_activesource = ConfigYesNo(default=False)
choicelist = []
for i in (5, 10, 15, 30, 45, 60):
	choicelist.append((i, ngettext("%d Second", "%d Seconds", i) % i))
config.hdmicec.workaround_turnbackon = ConfigSelection(default=0, choices=[(0, _("Disabled"))] + choicelist)
config.hdmicec.advanced_settings = ConfigYesNo(default=True)
config.hdmicec.default_settings = NoSave(ConfigYesNo(default=False))
config.hdmicec.debug = ConfigYesNo(default=False)
config.hdmicec.commandline = ConfigYesNo(default=False)

cmdfile = "/tmp/hdmicec_cmd"
msgfile = "/tmp/hdmicec_msg"
errfile = "/tmp/hdmicec_cmd_err.log"
hlpfile = "/tmp/hdmicec_cmd_hlp.txt"
cecinfo = "http://www.cec-o-matic.com"
VOLUME_FORWARDING_STATE_FILE = "/etc/enigma2/cec_volume_forwarding_dest"
VOLUME_FORWARDING_STATE_FILES = (VOLUME_FORWARDING_STATE_FILE, "/var/run/cec_volume_forwarding_dest")

WRONG_DATA_LENGTH = "<wrong data length>"
UNKNOWN = "<unknown>"
HDMI_CEC_CODE_MARKER = "ATV-CEC-20261026-01"
ACTIVE_SOURCE_SWITCH_INTERVAL_MS = 250
ACTIVE_SOURCE_CONFIRM_DELAY_MS = 100
TV_WAKEUP_ACTIVE_SOURCE_DELAY_MS = 300
TV_WAKEUP_SEQUENCE_INTERVAL_MS = 300
TV_POWER_STATUS_INITIAL_DELAY_MS = 300
TV_POWER_STATUS_RETRY_INTERVAL_MS = 2000
TV_POWER_STATUS_RETRIES = 10
TV_STANDBY_WAKE_GUARD_MS = 3000
SYSTEM_AUDIO_MODE_REQUEST_DELAY_MS = 1500
SYSTEM_AUDIO_MODE_REQUEST_INTERVAL_MS = 300
SYSTEM_AUDIO_MODE_REQUEST_RETRY_MS = 2500
SYSTEM_AUDIO_MODE_REQUEST_RETRIES = 2

CEC_VENDOR_UNKNOWN = 0x000000
CEC_VENDOR_ENIGMA2_STB = 0x000934
CEC_VENDOR_TOSHIBA = 0x000039
CEC_VENDOR_SAMSUNG = 0x0000F0
CEC_VENDOR_DENON = 0x0005CD
CEC_VENDOR_MARANTZ = 0x000678
CEC_VENDOR_LOEWE = 0x000982
CEC_VENDOR_ONKYO = 0x0009B0
CEC_VENDOR_MEDION = 0x000CB8
CEC_VENDOR_TOSHIBA2 = 0x000CE7
CEC_VENDOR_APPLE = 0x0010FA
CEC_VENDOR_PULSE_EIGHT = 0x001582
CEC_VENDOR_HARMAN_KARDON2 = 0x001950
CEC_VENDOR_GOOGLE = 0x001A11
CEC_VENDOR_AKAI = 0x0020C7
CEC_VENDOR_OPPO = 0x0022DE
CEC_VENDOR_AOC = 0x002467
CEC_VENDOR_AMAZON = 0x004571
CEC_VENDOR_LG = 0x00E091
CEC_VENDOR_PANASONIC = 0x008045
CEC_VENDOR_PHILIPS = 0x00903E
CEC_VENDOR_DAEWOO = 0x009053
CEC_VENDOR_YAMAHA = 0x00A0DE
CEC_VENDOR_GRUNDIG = 0x00D0D5
CEC_VENDOR_PIONEER = 0x00E036
CEC_VENDOR_SHARP = 0x08001F
CEC_VENDOR_SONY = 0x080046
CEC_VENDOR_BROADCOM = 0x18C086
CEC_VENDOR_TEUFEL = 0x232425
CEC_VENDOR_SHARP2 = 0x534850
CEC_VENDOR_MEDIATEK = 0x6D746B
CEC_VENDOR_VIZIO = 0x6B746D
CEC_VENDOR_BENQ = 0x8065E9
CEC_VENDOR_HARMAN_KARDON = 0x9C645E
CEC_OSD_NAME = "Enigma2 STB"


def getCecOsdName():
	name = fileReadLine("/etc/hostname", default=CEC_OSD_NAME, source="HdmiCec") or CEC_OSD_NAME
	name = name.split(".", 1)[0].strip() or CEC_OSD_NAME
	while len(name.encode(encoding='utf-8', errors='ignore')) > 14:
		name = name[:-1].strip()
	return name or CEC_OSD_NAME


CEC_VENDOR = {
	CEC_VENDOR_TOSHIBA: "Toshiba Regza Link",
	CEC_VENDOR_SAMSUNG: "Samsung Anynet+",
	CEC_VENDOR_DENON: "Denon",
	CEC_VENDOR_MARANTZ: "Marantz",
	CEC_VENDOR_LOEWE: "Loewe Digital Link",
	CEC_VENDOR_ONKYO: "Onkyo RIHD",
	CEC_VENDOR_MEDION: "Medion",
	CEC_VENDOR_TOSHIBA2: "Toshiba Regza Link",
	CEC_VENDOR_APPLE: "Apple",
	CEC_VENDOR_PULSE_EIGHT: "Pulse Eight",
	CEC_VENDOR_HARMAN_KARDON2: "Harman/Kardon",
	CEC_VENDOR_GOOGLE: "Google",
	CEC_VENDOR_AKAI: "Akai",
	CEC_VENDOR_OPPO: "OPPO",
	CEC_VENDOR_AOC: "AOC",
	CEC_VENDOR_AMAZON: "Amazon",
	CEC_VENDOR_PANASONIC: "Panasonic Viera Link",
	CEC_VENDOR_PHILIPS: "Philips EasyLink",
	CEC_VENDOR_DAEWOO: "Daewoo",
	CEC_VENDOR_YAMAHA: "Yamaha",
	CEC_VENDOR_GRUNDIG: "Grundig",
	CEC_VENDOR_PIONEER: "Pioneer",
	CEC_VENDOR_LG: "LG Simplink",
	CEC_VENDOR_SHARP: "Sharp Aquos Link",
	CEC_VENDOR_SONY: "Sony Bravia Sync",
	CEC_VENDOR_BROADCOM: "Broadcom",
	CEC_VENDOR_TEUFEL: "Teufel",
	CEC_VENDOR_SHARP2: "Sharp Aquos Link",
	CEC_VENDOR_MEDIATEK: "MediaTek",
	CEC_VENDOR_VIZIO: "Vizio",
	CEC_VENDOR_BENQ: "BenQ",
	CEC_VENDOR_HARMAN_KARDON: "Harman/Kardon",
	CEC_VENDOR_ENIGMA2_STB: "Enigma2 STB",
}

CEC = ["1.1", "1.2", "1.2a", "1.3", "1.3a", "1.4", "2.0", "unknown"]  # CEC Version's table.  CmdList from http://www.cec-o-matic.com

CECintcmd = {
	"Active Source": "sourceactive",
	"Device Vendor ID": "vendorid",
	"Give Device Vendor ID": "vendorrequest",
	"Give Device Power Status": "powerstate",
	"Give System Audio Mode Status": "givesystemaudiostatus",
	"Image View On": "wakeup",
	"Inactive Source": "sourceinactive",
	"Menu Status Activated": "menuactive",
	"Menu Status Deactivated": "menuinactive",
	"Report Physical Address": "reportaddress",
	"Report Power Status On": "poweractive",
	"Report Power Status Standby": "powerinactive",
	"Request Active Source": "requestactivesource",
	"Set Stream Path": "setstreampath",
	"Set OSD Name": "osdname",
	"Set System Audio Mode Off": "deactivatesystemaudiomode",
	"Set System Audio Mode On": "activatesystemaudiomode",
	"Standby": "standby",
	"System Audio Mode Request": "setsystemaudiomode",
	"User Control Pressed Power Off": "keypoweroff",
	"User Control Pressed Power On": "keypoweron",
	"Volume Down": "volumedown",
	"Volume Mute": "volumemute",
	"Volume Up": "volumeup"
}

CECaddr = {
	0x00: "<TV>",
	0x01: "<Recording 1>",
	0x02: "<Recording 2>",
	0x03: "<Tuner 1>",
	0x04: "<Playback 1>",
	0x05: "<Audio System>",
	0x06: "<Tuner 2>",
	0x07: "<Tuner 3>",
	0x08: "<Playback 2>",
	0x09: "<Playback 3>",
	0x0A: "<Tuner 4>",
	0x0B: "<Playback 2>",
	0x0C: "<Reserved>",
	0x0D: "<Reserved>",
	0x0E: "<Specific>",
	0x0F: "<Broadcast>"
}

CECcmd = {
	0x00: "<Feature Abort>",
	0x04: "<Image View On>",
	0x05: "<Tuner Step Increment>",
	0x06: "<Tuner Step Decrement>",
	0x07: "<Tuner Device Status>",
	0x08: "<Give Tuner Device Status>",
	0x09: "<Record On>",
	0x0A: "<Record Status>",
	0x0B: "<Record Off>",
	0x0D: "<Text View On>",
	0x0F: "<Record TV Screen>",
	0x1A: "<Give Deck Status>",
	0x1B: "<Deck Status>",
	0x32: "<Set Menu Language>",
	0x33: "<Clear Analogue Timer>",
	0x34: "<Set Analogue Timer>",
	0x35: "<Timer Status>",
	0x36: "<Standby>",
	0x41: "<Play>",
	0x42: "<Deck Control>",
	0x43: "<Timer Cleared Status>",
	0x44: "<User Control Pressed>",
	0x45: "<User Control Released>",
	0x46: "<Give OSD Name>",
	0x47: "<Set OSD Name>",
	0x64: "<Set OSD String>",
	0x67: "<Set Timer Program Title>",
	0x70: "<System Audio Mode Request>",
	0x71: "<Give Audio Status>",
	0x72: "<Set System Audio Mode>",
	0x7A: "<Report Audio Status>",
	0x7D: "<Give System Audio Mode Status>",
	0x7E: "<System Audio Mode Status>",
	0x80: "<Routing Change>",
	0x81: "<Routing Information>",
	0x82: "<Active Source>",
	0x83: "<Give Physical Address>",
	0x84: "<Report Physical Address>",
	0x85: "<Request Active Source>",
	0x86: "<Set Stream Path>",
	0x87: "<Reporting Device Vendor ID>",  # Device (TV, AV receiver, audio device) returns its vendor ID (3 bytes).
	0x89: "<Vendor Command><Vendor Specific Data>",
	0x8A: "<Vendor Remote Button Down><Vendor Specific RC Code>",
	0x8B: "<Vendor Remote Button Up>",
	0x8C: "<Request Device Vendor ID>",  # Request vendor ID from device(TV, AV receiver, audio device).
	0x8D: "<Menu Request>",
	0x8E: "<Menu Status>",
	0x8F: "<Give Device Power Status>",
	0x90: "<Report Power Status>",
	0x91: "<Get Menu Language>",
	0x92: "<Select Analogue Service>",
	0x93: "<Select Digital Service>",
	0x97: "<Set Digital Timer>",
	0x99: "<Clear Digital Timer>",
	0x9A: "<Set Audio Rate>",
	0x9D: "<Inactive Source>",
	0x9E: "<CEC Version>",
	0x9F: "<Get CEC Version>",
	0xA0: "<Vendor Command With ID>",
	0xA1: "<Clear External Timer>",
	0xA2: "<Set External Timer>",
	0xA5: "<Give Features>",
	0xA6: "<Report Features>",
	0xFF: "<Abort>"
}

CECdat = {
	0x00: {
		0x00: "<Unrecognized opcode>",
		0x01: "<Not in correct mode to respond>",
		0x02: "<Cannot provide source>",
		0x03: "<Invalid operand>",
		0x04: "<Refused>"
	},
	0x08: {
		0x01: "<On>",
		0x02: "<Off>",
		0x03: "<Once>"
	},
	0x0A: {
		0x01: "<Recording currently selected source>",
		0x02: "<Recording Digital Service>",
		0x03: "<Recording Analogue Service>",
		0x04: "<Recording External Input>",
		0x05: "<No recording - unable to record Digital Service>",
		0x06: "<No recording - unable to record Analogue Service>",
		0x07: "<No recording - unable to select required Service>",
		0x09: "<No recording - unable External plug number>",
		0x0A: "<No recording - unable External plug number>",
		0x0B: "<No recording - CA system not supported>",
		0x0C: "<No recording - No or Insufficent CA Entitlements>",
		0x0D: "<No recording - No allowed to copy source>",
		0x0E: "<No recording - No futher copies allowed>",
		0x10: "<No recording - no media>",
		0x11: "<No recording - playing>",
		0x12: "<No recording - already recording>",
		0x13: "<No recording - media protected>",
		0x14: "<No recording - no source signa>",
		0x15: "<No recording - media problem>",
		0x16: "<No recording - no enough space available>",
		0x17: "<No recording - Parental Lock On>",
		0x1A: "<Recording terminated normally>",
		0x1B: "<Recording has already terminated>",
		0x1F: "<No recording - other reason>"
	},
	0x1B: {
		0x11: "<Play>",
		0x12: "<Record",
		0x13: "<Play Reverse>",
		0x14: "<Still>",
		0x15: "<Slow>",
		0x16: "<Slow Reverse>",
		0x17: "<Fast Forward>",
		0x18: "<Fast Reverse>",
		0x19: "<No Media>",
		0x1A: "<Stop>",
		0x1B: "<Skip Forward / Wind>",
		0x1C: "<Skip Reverse / Rewind>",
		0x1D: "<Index Search Forward>",
		0x1E: "<Index Search Reverse>",
		0x1F: "<Other Status>"
	},
	0x1A: {
		0x01: "<On>",
		0x02: "<Off>",
		0x03: "<Once>"
	},
	0x41: {
		0x05: "<Play Forward Min Speed>",
		0x06: "<Play Forward Medium Speed>",
		0x07: "<Play Forward Max Speed>",
		0x09: "<Play Reverse Min Speed>",
		0x0A: "<Play Reverse Medium Speed>",
		0x0B: "<Play Reverse Max Speed>",
		0x15: "<Slow Forward Min Speed>",
		0x16: "<Slow Forward Medium Speed>",
		0x17: "<Slow Forward Max Speed>",
		0x19: "<Slow Reverse Min Speed>",
		0x1A: "<Slow Reverse Medium Speed>",
		0x1B: "<Slow Reverse Max Speed>",
		0x20: "<Play Reverse>",
		0x24: "<Play Forward>",
		0x25: "<Play Still>"
	},
	0x42: {
		0x01: "<Skip Forward / Wind>",
		0x02: "<Skip Reverse / Rewind",
		0x03: "<Stop>",
		0x04: "<Eject>"
	},
	0x43: {
		0x00: "<Timer not cleared - recording>",
		0x01: "<Timer not cleared - no matching>",
		0x02: "<Timer not cleared - no info available>",
		0x80: "<Timer cleared>"
	},
	0x44: {
		0x00: "<Select>",
		0x01: "<Up>",
		0x02: "<Down>",
		0x03: "<Left>",
		0x04: "<Right>",
		0x05: "<Right-Up>",
		0x06: "<Right-Down>",
		0x07: "<Left-Up>",
		0x08: "<Left-Down>",
		0x09: "<Root Menu>",
		0x0A: "<Setup Menu>",
		0x0B: "<Contents Menu>",
		0x0C: "<Favorite Menu>",
		0x0D: "<Exit>",
		0x0E: "<Reserved 0x0E>",
		0x0F: "<Reserved 0x0F>",
		0x10: "<Media Top Menu>",
		0x11: "<Media Context-sensitive Menu>",
		0x12: "<Reserved 0x12>",
		0x13: "<Reserved 0x13>",
		0x14: "<Reserved 0x14>",
		0x15: "<Reserved 0x15>",
		0x16: "<Reserved 0x16>",
		0x17: "<Reserved 0x17>",
		0x18: "<Reserved 0x18>",
		0x19: "<Reserved 0x19>",
		0x1A: "<Reserved 0x1A>",
		0x1B: "<Reserved 0x1B>",
		0x1C: "<Reserved 0x1C>",
		0x1D: "<Number Entry Mode>",
		0x1E: "<Number 11>",
		0x1F: "<Number 12>",
		0x20: "<Number 0 or Number 10>",
		0x21: "<Number 1>",
		0x22: "<Number 2>",
		0x23: "<Number 3>",
		0x24: "<Number 4>",
		0x25: "<Number 5>",
		0x26: "<Number 6>",
		0x27: "<Number 7>",
		0x28: "<Number 8>",
		0x29: "<Number 9>",
		0x2A: "<Dot>",
		0x2B: "<Enter>",
		0x2C: "<Clear>",
		0x2D: "<Reserved 0x2D>",
		0x2E: "<Reserved 0x2E>",
		0x2F: "<Next Favorite>",
		0x30: "<Channel Up>",
		0x31: "<Channel Down>",
		0x32: "<Previous Channel>",
		0x33: "<Sound Select>",
		0x34: "<Input Select>",
		0x35: "<Display Informationen>",
		0x36: "<Help>",
		0x37: "<Page Up>",
		0x38: "<Page Down>",
		0x39: "<Reserved 0x39>",
		0x3A: "<Reserved 0x3A>",
		0x3B: "<Reserved 0x3B>",
		0x3C: "<Reserved 0x3C>",
		0x3D: "<Reserved 0x3D>",
		0x3E: "<Reserved 0x3E>",
		0x3F: "<Reserved 0x3F>",
		0x40: "<Power>",
		0x41: "<Volume Up>",
		0x42: "<Volume Down>",
		0x43: "<Mute>",
		0x44: "<Play>",
		0x45: "<Stop>",
		0x46: "<Pause>",
		0x47: "<Record>",
		0x48: "<Rewind>",
		0x49: "<Fast Forward>",
		0x4A: "<Eject>",
		0x4B: "<Forward>",
		0x4C: "<Backward>",
		0x4D: "<Stop-Record>",
		0x4E: "<Pause-Record>",
		0x4F: "<Reserved 0x4F>",
		0x50: "<Angle>",
		0x51: "<Sub Picture>",
		0x52: "<Video On Demand>",
		0x53: "<Electronic Program Guide>",
		0x54: "<Timer programming>",
		0x55: "<Initial Configuration>",
		0x56: "<Reserved 0x56>",
		0x57: "<Reserved 0x57>",
		0x58: "<Reserved 0x58>",
		0x59: "<Reserved 0x59>",
		0x5A: "<Reserved 0x5A>",
		0x5B: "<Reserved 0x5B>",
		0x5C: "<Reserved 0x5C>",
		0x5D: "<Reserved 0x5D>",
		0x5E: "<Reserved 0x5E>",
		0x5F: "<Reserved 0x5F>",
		0x60: "<Play Function>",
		0x61: "<Pause-Play Function>",
		0x62: "<Record Function>",
		0x63: "<Pause-Record Function>",
		0x64: "<Stop Function>",
		0x65: "<Mute Function>",
		0x66: "<Restore Volume Function>",
		0x67: "<Tune Function>",
		0x68: "<Select Media Function>",
		0x69: "<Select A/V Input Function>",
		0x6A: "<Select Audio Input Function>",
		0x6B: "<Power Toggle Function>",
		0x6C: "<Power Off Function>",
		0x6D: "<Power On Function>",
		0x6E: "<Reserved 0x6E>",
		0x6F: "<Reserved 0x6E>",
		0x70: "<Reserved 0x70>",
		0x71: "<F1 (Blue)>",
		0x72: "<F2 (Red)>",
		0x73: "<F3 (Green)>",
		0x74: "<F4 (Yellow)>",
		0x75: "<F5>",
		0x76: "<Data>",
		0x77: "<Reserved 0x77>",
		0x78: "<Reserved 0x78>",
		0x79: "<Reserved 0x79>",
		0x7A: "<Reserved 0x7A>",
		0x7B: "<Reserved 0x7B>",
		0x7C: "<Reserved 0x7C>",
		0x7D: "<Reserved 0x7D>",
		0x7E: "<Reserved 0x7E>",
		0x7F: "<Reserved 0x7F>"
	},
	0x64: {
		0x00: "<Display for default time>",
		0x40: "<Display until cleared>",
		0x80: "<Clear previous message>",
		0xC0: "<Reserved for future use>"
	},
	0x72: {
		0x00: "<Off>",
		0x01: "<On>"
	},
	0x7E: {
		0x00: "<Off>",
		0x01: "<On>"
	},
	0x84: {
		0x00: "<TV>",
		0x01: "<Recording Device>",
		0x02: "<Reserved>",
		0x03: "<Tuner>",
		0x04: "<Playback Devive>",
		0x05: "<Audio System>",
		0x06: "<Pure CEC Switch>",
		0x07: "<Video Processor>"
	},
	0x8D: {
		0x00: "<Activate>",
		0x01: "<Deactivate>",
		0x02: "<Query>"
	},
	0x8E: {
		0x00: "<Activated>",
		0x01: "<Deactivated>"
	},
	0x90: {
		0x00: "<On>",
		0x01: "<Standby>",
		0x02: "<In transition Standby to On>",
		0x03: "<In transition On to Standby>"
	},
	0x9A: {
		0x00: "<Rate Control Off>",
		0x01: "<WRC Standard Rate: 100% rate>",
		0x02: "<WRC Fast Rate: Max 101% rate>",
		0x03: "<WRC Slow Rate: Min 99% rate",
		0x04: "<NRC Standard Rate: 100% rate>",
		0x05: "<NRC Fast Rate: Max 100.1% rate>",
		0x06: "<NRC Slow Rate: Min 99.9% rate"
	},
	0x9E: {
		0x00: "<1.1>",
		0x01: "<1.2>",
		0x02: "<1.2a>",
		0x03: "<1.3>",
		0x04: "<1.3a>",
		0x05: "<1.4>",
		0x06: "<2.0>"
	},
}


class HdmiCec:
	instance = None
	KEY_VOLUP = 115
	KEY_VOLDOWN = 114
	KEY_VOLMUTE = 113

	def __init__(self):
		try:
			if HdmiCec.instance:
				raise AssertionError("only one HdmiCec instance is allowed!")
		except Exception:
			pass
		HdmiCec.instance = self

		self.wait = eTimer()
		self.wait.timeout.get().append(self.sendCmd)
		self.queue = []
		self.messages = []
		self.lastUserControlKeys = {}
		self.activeSourceTimer = eTimer()
		self.activeSourceTimer.callback.append(self.sendActiveSourceCommand)
		self.activeSourceMessages = []
		self.activeSourceWakeupDelayPending = False
		self.tvWakeupTimer = eTimer()
		self.tvWakeupTimer.callback.append(self.sendTvWakeupCommand)
		self.tvWakeupMessages = []
		self.tvWakeupInitiated = False
		self.tvPowerStatusTimer = eTimer()
		self.tvPowerStatusTimer.callback.append(self.requestTvPowerStatus)
		self.tvPowerStatusPolling = False
		self.tvPowerStatusRequestCounter = 0
		self.tvPowerStatusActivityHandled = False
		self.tvStandbyWakeGuardUntil = 0.0
		self.systemAudioModeTimer = eTimer()
		self.systemAudioModeTimer.callback.append(self.requestSystemAudioMode)
		self.systemAudioModeMessages = []
		self.systemAudioModeRequestCounter = 0

		self.handleTimer = eTimer()
		self.stateTimer = eTimer()
		self.stateTimer.callback.append(self.stateTimeout)
		self.repeatTimer = eTimer()
		self.repeatTimer.callback.append(self.repeatMessages)
		self.cmdPollTimer = eTimer()
		self.cmdPollTimer.callback.append(self.CECcmdline)
		self.cmdWaitTimer = eTimer()
		self.repeatCounter = 0
		self.allowBroadcastStandby = False
		self.what = ""
		self.tv_lastrequest = ""
		self.tv_powerstate = "unknown"
		self.tv_state_pending = config.hdmicec.enabled.value
		# Navigation decides whether startup is interactive or a timer boot into standby.
		self.startupPending = True
		self.tv_skip_messages = False
		self.activesource = False
		self.firstrun = True
		self.standbytime = 0
		self.disk_full = False
		self.start_log = True
		self.devices = {}
		self.tv_vendor = CEC_VENDOR_UNKNOWN
		self.audio_system_present = False
		self.system_audio_mode = None
		self.local_vendor_id = CEC_VENDOR_ENIGMA2_STB

		if config.hdmicec.enabled.value:
			self.sethdmipreemphasis()
			self.checkifPowerupWithoutWakingTv()  # Initially write "False" to file, see below.

		eHdmiCEC.getInstance().messageReceived.get().append(self.messageReceived)
		config.misc.standbyCounter.addNotifier(self.onEnterStandby, initial_call=False)
		config.misc.DeepStandby.addNotifier(self.onEnterDeepStandby, initial_call=False)

		self.volumeForwardingEnabled = False
		self.volumeForwardingDestination = 0
		if config.hdmicec.enabled.value and config.hdmicec.volume_forwarding.value and not self._restoreVolumeForwardingState():
			self.updateVolumeForwardingState(persist=False)
		eActionMap.getInstance().bindAction("", -maxsize - 1, self.keyEvent)
		config.hdmicec.volume_forwarding.addNotifier(self.configVolumeForwarding, initial_call=False)

		# Workaround for needless messages after cancel settings.
		self.old_configReportActiveMenu = config.hdmicec.report_active_menu.value
		self.old_configTVstate = config.hdmicec.check_tv_state.value or (config.hdmicec.tv_standby_notinputactive.value and config.hdmicec.control_tv_standby.value)
		#
		config.hdmicec.report_active_menu.addNotifier(self.configReportActiveMenu, initial_call=False)
		config.hdmicec.check_tv_state.addNotifier(self.configTVstate, initial_call=False)
		config.hdmicec.tv_standby_notinputactive.addNotifier(self.configTVstate, initial_call=False)
		config.hdmicec.control_tv_standby.addNotifier(self.configTVstate, initial_call=False)

		config.hdmicec.enabled.addNotifier(self.configEnabled)
		config.hdmicec.commandline.addNotifier(self.CECcmdstart)

		self.updateDevice(eHdmiCEC.getInstance().getLogicalAddress(), vendor=self.local_vendor_id, name=getCecOsdName())
		self.CECwritedebug(f"[HdmiCec] code marker: {HDMI_CEC_CODE_MARKER}", True)
		if config.hdmicec.enabled.value:
			self.checkTVstate("firstrun")
		self.sendMessage(0, "vendorrequest")
		self.sendMessage(5, "vendorrequest")
		self.sendMessage(5, "givesystemaudiostatus")
		self.scheduleSystemAudioModeRequest(reset=True)

	def _saveVolumeForwardingState(self):
		saved = False
		for path in VOLUME_FORWARDING_STATE_FILES:
			try:
				with open(path, "w") as f:
					f.write(str(self.volumeForwardingDestination))
				saved = True
			except OSError as e:
				if path == VOLUME_FORWARDING_STATE_FILE:
					self.CECwritedebug(f"[HdmiCec] could not save persistent volume forwarding state: {e}", True)
		if not saved:
			self.CECwritedebug("[HdmiCec] could not save volume forwarding state", True)

	def _restoreVolumeForwardingState(self):
		for path in VOLUME_FORWARDING_STATE_FILES:
			try:
				if not exists(path):
					continue
				with open(path) as f:
					destination = int(f.read().strip(), 10)
				if destination not in (0, 5):
					self._clearVolumeForwardingState()
					return False
				self.volumeForwardingDestination = destination
				self.volumeForwardingEnabled = True
				if destination == 5:
					self.audio_system_present = True
				if path != VOLUME_FORWARDING_STATE_FILE:
					self._saveVolumeForwardingState()
				self.CECwritedebug(f"[HdmiCec] volume forwarding state restored: device {destination:02x}", True)
				return True
			except (OSError, ValueError) as e:
				self.CECwritedebug(f"[HdmiCec] could not restore volume forwarding state from {path}: {e}", True)
				self._clearVolumeForwardingState()
				return False
		return False

	def _clearVolumeForwardingState(self):
		for path in VOLUME_FORWARDING_STATE_FILES:
			try:
				if exists(path):
					remove(path)
			except OSError as e:
				self.CECwritedebug(f"[HdmiCec] could not clear volume forwarding state {path}: {e}", True)

	def getPhysicalAddress(self):
		physicaladdress = eHdmiCEC.getInstance().getPhysicalAddress()
		hexstring = f"{physicaladdress:04x}"
		return hexstring[0] + "." + hexstring[1] + "." + hexstring[2] + "." + hexstring[3]

	def setFixedPhysicalAddress(self, address):
		if address != config.hdmicec.fixed_physical_address.value:
			config.hdmicec.fixed_physical_address.value = address
			config.hdmicec.fixed_physical_address.save()
		hexstring = address[0] + address[2] + address[4] + address[6]
		eHdmiCEC.getInstance().setFixedPhysicalAddress(int(float.fromhex(hexstring)))

	def getMessageData(self, message):
		length = message.getDataLength()
		return "".join(chr(message.getDataByte(i) & 0xFF) for i in range(length)), length

	def dataByte(self, data, index):
		item = data[index]
		return item if isinstance(item, int) else ord(item)

	def dataBytes(self, data, length):
		return [self.dataByte(data, idx) for idx in range(min(length, len(data)))]

	def payloadBytes(self, data):
		if isinstance(data, bytes):
			return data
		if isinstance(data, bytearray):
			return bytes(data)
		return data.encode("ISO-8859-1")

	def sendCecMessage(self, address, cmd, data):
		if not config.hdmicec.enabled.value:
			return
		payload = self.payloadBytes(data)
		if cmd == 0x44:
			# Feature Abort identifies the opcode only; retain the last key per destination.
			self.lastUserControlKeys[address] = payload[0] if payload else None
		eHdmiCEC.getInstance().sendMessageBytes(address, cmd, payload.hex().upper())

	def isReceiverActive(self):
		return not self.startupPending and not Screens.Standby.inStandby

	def activeSourceInterval(self):
		return max(config.hdmicec.minimum_send_interval.value or 0, ACTIVE_SOURCE_SWITCH_INTERVAL_MS)

	def setTvStatePending(self, pending):
		if self.tv_state_pending != pending:
			self.CECwritedebug(f"[HdmiCec] TV state pending: {pending}", True)
		self.tv_state_pending = pending
		tvstate = Screens.Standby.TVinStandby
		if tvstate is not None and getattr(tvstate, "hdmicec_ok", False):
			tvstate.hdmicec_pending = pending

	def useExtendedTvWakeup(self):
		return self.tv_vendor in (CEC_VENDOR_UNKNOWN, CEC_VENDOR_MEDIATEK)

	def startTvStandbyWakeGuard(self):
		self.tvStandbyWakeGuardUntil = monotonic() + (TV_STANDBY_WAKE_GUARD_MS / 1000.0)
		self.CECwritedebug(f"[HdmiCec] guard TV standby for {TV_STANDBY_WAKE_GUARD_MS} ms during receiver wakeup", True)

	def tvStandbyWakeGuardActive(self):
		return monotonic() < self.tvStandbyWakeGuardUntil

	def stopTvWakeupSequence(self):
		active = False
		if self.tvWakeupTimer.isActive():
			self.tvWakeupTimer.stop()
			active = True
		if self.tvWakeupMessages:
			self.tvWakeupMessages = []
			active = True
		self.tvWakeupInitiated = False
		return active

	def startTvWakeupSequence(self):
		if not config.hdmicec.enabled.value or not config.hdmicec.control_tv_wakeup.value:
			return
		self.setTvStatePending(True)
		self.stopTvWakeupSequence()
		self.tvWakeupInitiated = True
		self.sendMessage(0, "wakeup", immediate=True)
		if self.useExtendedTvWakeup():
			self.CECwritedebug(f"[HdmiCec] use extended TV wakeup sequence for {self.vendorName(self.tv_vendor)}", True)
			self.sendMessage(0, "textviewon", immediate=True)
			self.tvWakeupMessages = [(0, "keypoweron"), (0, "keyrelease")]
			self.tvWakeupTimer.start(TV_WAKEUP_SEQUENCE_INTERVAL_MS, True)
		if not config.hdmicec.report_active_source.value:
			self.startTvPowerStatusPolling()

	def sendTvWakeupCommand(self):
		if Screens.Standby.inStandby or self.what == "standby":
			self.stopTvWakeupSequence()
			self.stopTvPowerStatusPolling()
			self.setTvStatePending(False)
			return
		if self.tvWakeupMessages:
			address, message = self.tvWakeupMessages.pop(0)
			self.sendMessage(address, message, immediate=True)
			if self.tvWakeupMessages:
				self.tvWakeupTimer.start(TV_WAKEUP_SEQUENCE_INTERVAL_MS, True)

	def stopTvPowerStatusPolling(self):
		active = self.tvPowerStatusPolling or self.tvPowerStatusTimer.isActive()
		if self.tvPowerStatusTimer.isActive():
			self.tvPowerStatusTimer.stop()
		self.tvPowerStatusPolling = False
		self.tvPowerStatusRequestCounter = 0
		self.tvPowerStatusActivityHandled = False
		self.tvWakeupInitiated = False
		return active

	def startTvPowerStatusPolling(self, delay=TV_POWER_STATUS_INITIAL_DELAY_MS):
		if not config.hdmicec.enabled.value or not config.hdmicec.control_tv_wakeup.value or not self.tvWakeupInitiated or Screens.Standby.inStandby:
			return
		if self.tvPowerStatusTimer.isActive():
			self.tvPowerStatusTimer.stop()
		self.tvPowerStatusPolling = True
		self.tvPowerStatusRequestCounter = 0
		self.tvPowerStatusActivityHandled = False
		self.setTvStatePending(True)
		self.CECwritedebug(f"[HdmiCec] query TV power status in {delay} ms", True)
		self.tvPowerStatusTimer.start(delay, True)

	def requestTvPowerStatus(self):
		if Screens.Standby.inStandby or self.what == "standby" or not config.hdmicec.control_tv_wakeup.value:
			self.stopTvPowerStatusPolling()
			self.setTvStatePending(False)
			return
		if self.tvPowerStatusRequestCounter > TV_POWER_STATUS_RETRIES:
			self.CECwritedebug("[HdmiCec] TV power status was not confirmed after wakeup", True)
			self.stopTvPowerStatusPolling()
			self.setTvStatePending(False)
			return
		self.tvPowerStatusRequestCounter += 1
		self.tvPowerStatusActivityHandled = False
		self.CECwritedebug(f"[HdmiCec] request TV power status ({self.tvPowerStatusRequestCounter}/{TV_POWER_STATUS_RETRIES + 1})", True)
		self.sendMessage(0, "powerstate", immediate=True)
		self.tvPowerStatusTimer.start(TV_POWER_STATUS_RETRY_INTERVAL_MS, True)

	def scheduleActiveSourceReannouncement(self, reason):
		if not config.hdmicec.report_active_source.value or Screens.Standby.inStandby or self.what == "standby":
			return
		if self.activeSourceWakeupDelayPending:
			self.CECwritedebug(f"[HdmiCec] {reason}, keep initial active source delay", True)
			return
		self.CECwritedebug(f"[HdmiCec] {reason}, repeat active source in {ACTIVE_SOURCE_CONFIRM_DELAY_MS} ms", True)
		self.stopActiveSourceSequence()
		self.activeSourceMessages = [(0, "sourceactive")]
		self.activeSourceTimer.start(ACTIVE_SOURCE_CONFIRM_DELAY_MS, True)

	def confirmTvWakeup(self):
		if not self.tvPowerStatusPolling:
			return
		self.stopTvPowerStatusPolling()
		if config.hdmicec.report_active_source.value:
			self.scheduleActiveSourceReannouncement("TV power on confirmed")
		else:
			self.setTvStatePending(False)

	def stopActiveSourceSequence(self):
		active = False
		if self.activeSourceTimer.isActive():
			self.activeSourceTimer.stop()
			active = True
		if self.activeSourceMessages:
			active = True
		self.activeSourceMessages = []
		self.activeSourceWakeupDelayPending = False
		return active

	def startActiveSourceSequence(self):
		if not config.hdmicec.enabled.value or not config.hdmicec.report_active_source.value or not self.isReceiverActive():
			return
		self.stopActiveSourceSequence()
		self.activeSourceMessages = [(0, "sourceactive")]
		if config.hdmicec.report_active_menu.value:
			self.activeSourceMessages.append((0, "menuactive"))
		delay = TV_WAKEUP_ACTIVE_SOURCE_DELAY_MS if self.tvWakeupInitiated else 0
		if delay:
			self.activeSourceWakeupDelayPending = True
			self.CECwritedebug(f"[HdmiCec] announce receiver as active source in {delay} ms", True)
			self.activeSourceTimer.start(delay, True)
		else:
			self.CECwritedebug("[HdmiCec] announce receiver as active source", True)
			self.sendActiveSourceCommand()
		if config.hdmicec.control_tv_wakeup.value and self.tvWakeupInitiated:
			self.startTvPowerStatusPolling(delay + TV_POWER_STATUS_INITIAL_DELAY_MS)

	def sendActiveSourceCommand(self):
		if Screens.Standby.inStandby or self.what == "standby":
			self.stopActiveSourceSequence()
			self.stopTvPowerStatusPolling()
			self.setTvStatePending(False)
			return
		if self.activeSourceMessages:
			self.activeSourceWakeupDelayPending = False
			address, message = self.activeSourceMessages.pop(0)
			self.sendMessage(address, message, immediate=True)
			if message == "sourceactive":
				self.activesource = True
			if self.activeSourceMessages:
				self.activeSourceTimer.start(self.activeSourceInterval(), True)
				return
		if not self.tvPowerStatusPolling:
			self.setTvStatePending(False)

	def shouldRequestSystemAudioMode(self):
		return (
			config.hdmicec.enabled.value and
			config.hdmicec.volume_forwarding.value and
			config.hdmicec.control_receiver_wakeup.value and
			not self.system_audio_mode and
			self.what != "standby" and
			self.isReceiverActive()
		)

	def scheduleSystemAudioModeRequest(self, delay=SYSTEM_AUDIO_MODE_REQUEST_DELAY_MS, reset=False):
		if reset:
			self.systemAudioModeRequestCounter = 0
			self.systemAudioModeMessages = []
		if self.shouldRequestSystemAudioMode() and not self.systemAudioModeTimer.isActive():
			self.systemAudioModeTimer.start(delay, True)

	def requestSystemAudioMode(self):
		if not self.shouldRequestSystemAudioMode():
			self.systemAudioModeMessages = []
			return
		if self.systemAudioModeMessages:
			address, message = self.systemAudioModeMessages.pop(0)
			self.sendMessage(address, message)
			if self.systemAudioModeMessages:
				self.systemAudioModeTimer.start(SYSTEM_AUDIO_MODE_REQUEST_INTERVAL_MS, True)
			elif self.shouldRequestSystemAudioMode() and self.systemAudioModeRequestCounter <= SYSTEM_AUDIO_MODE_REQUEST_RETRIES:
				self.systemAudioModeTimer.start(SYSTEM_AUDIO_MODE_REQUEST_RETRY_MS, True)
			return
		if self.shouldRequestSystemAudioMode():
			self.systemAudioModeRequestCounter += 1
			self.CECwritedebug(f"[HdmiCec] request system audio mode for volume forwarding ({self.systemAudioModeRequestCounter})", True)
			self.systemAudioModeMessages = [
				(5, "powerstate"),
				(5, "vendorrequest"),
				(5, "givephysicaladdress"),
				(5, "keypoweron"),
				(5, "keyrelease"),
				(5, "setsystemaudiomode"),
				(5, "givesystemaudiostatus"),
			]
			self.requestSystemAudioMode()

	def getVolumeDestination(self):
		# Fall back to device detection only until System Audio Mode is reported.
		useAudioSystem = self.audio_system_present if self.system_audio_mode is None else self.system_audio_mode
		return 5 if useAudioSystem else 0

	def updateVolumeForwardingState(self, announce=False, persist=True):
		if not config.hdmicec.enabled.value or not config.hdmicec.volume_forwarding.value:
			self.volumeForwardingEnabled = False
			if persist:
				self._clearVolumeForwardingState()
			return
		self.volumeForwardingDestination = self.getVolumeDestination()
		if self.volumeForwardingDestination == 0 and self.tv_vendor == CEC_VENDOR_LG:
			self.volumeForwardingEnabled = False
			if persist:
				self._clearVolumeForwardingState()
			if announce:
				self.CECwritedebug("[HdmiCec] direct LG TV volume forwarding disabled without audio system", True)
			return
		self.volumeForwardingEnabled = True
		if persist:
			self._saveVolumeForwardingState()
		if announce:
			self.CECwritedebug(f"[HdmiCec] volume forwarding to device {self.volumeForwardingDestination:02x} enabled (system audio mode: {self.system_audio_mode})", True)

	def vendorName(self, vendor):
		return CEC_VENDOR.get(vendor, f"0x{vendor:06X}")

	def physicalAddressText(self, address):
		hexstring = f"{address & 0xFFFF:04x}"
		return hexstring[0] + "." + hexstring[1] + "." + hexstring[2] + "." + hexstring[3]

	def isUpstreamPath(self, parent, child):
		parent_nibbles = [(parent >> shift) & 0xF for shift in (12, 8, 4, 0)]
		child_nibbles = [(child >> shift) & 0xF for shift in (12, 8, 4, 0)]
		if parent in (0x0000, 0xFFFF) or child in (0x0000, 0xFFFF) or parent == child:
			return False
		parent_depth = 0
		for item in parent_nibbles:
			if item == 0:
				break
			parent_depth += 1
		child_depth = 0
		for item in child_nibbles:
			if item == 0:
				break
			child_depth += 1
		return parent_depth < child_depth and parent_nibbles[:parent_depth] == child_nibbles[:parent_depth]

	def updateDevice(self, address, vendor=None, physical=None, device_type=None, name=None):
		if address < 0 or address > 0x0F:
			return
		device = self.devices.setdefault(address, {})
		if vendor is not None and device.get("vendor") != vendor:
			device["vendor"] = vendor
			if address == 0:
				self.tv_vendor = vendor
			elif address == 5:
				self.audio_system_present = True
			if address in (0, 5):
				self.updateVolumeForwardingState(config.hdmicec.volume_forwarding.value)
			if address == 5:
				self.scheduleSystemAudioModeRequest()
			self.CECwritedebug(f"[HdmiCec] device {address:02X} vendor: {self.vendorName(vendor)} (0x{vendor:06X})", True)
		if physical is not None:
			device["physical"] = physical
		if device_type is not None:
			device["type"] = device_type
			if address == 5 or device_type == 5:
				self.audio_system_present = True
				self.updateVolumeForwardingState(config.hdmicec.volume_forwarding.value)
				self.scheduleSystemAudioModeRequest()
				if physical is not None and self.isUpstreamPath(physical, eHdmiCEC.getInstance().getPhysicalAddress()):
					self.CECwritedebug(f"[HdmiCec] audio system detected upstream: {self.physicalAddressText(physical)} -> {self.getPhysicalAddress()}", True)
		if name:
			device["name"] = name

	def getDeviceVendor(self, address):
		return self.devices.get(address, {}).get("vendor", CEC_VENDOR_UNKNOWN)

	def getAdvertisedVendor(self, destination):
		return self.local_vendor_id

	def vendorPayload(self, vendor):
		return pack("BBB", (vendor >> 16) & 0xFF, (vendor >> 8) & 0xFF, vendor & 0xFF)

	def deviceTypeFeature(self):
		return {
			0: 0x80,
			1: 0x40,
			3: 0x20,
			4: 0x10,
			5: 0x08,
			6: 0x04,
			7: 0x04,
		}.get(eHdmiCEC.getInstance().getDeviceType(), 0x40)

	def sendRawMessage(self, address, cmd, payload):
		if not config.hdmicec.enabled.value:
			return
		data = bytes(payload)
		if config.misc.DeepStandby.value or not config.hdmicec.minimum_send_interval.value:
			if config.hdmicec.debug.value:
				self.debugTx(address, cmd, data)
			self.sendCecMessage(address, cmd, data)
		else:
			self.queue.append((address, cmd, data))
			if not self.wait.isActive():
				self.wait.start(config.hdmicec.minimum_send_interval.value, True)

	def sendVolumeKey(self, key):
		address = self.getVolumeDestination()
		self.volumeForwardingDestination = address
		self.sendRawMessage(address, 0x44, (key,))
		self.sendRawMessage(address, 0x45, ())

	def handleVendorCommand(self, address, cmd, data, length):
		payload = self.dataBytes(data, length)
		vendor = self.getDeviceVendor(address)
		params = payload
		if cmd == 0xA0:
			if len(payload) < 3:
				return False
			vendor = (payload[0] << 16) | (payload[1] << 8) | payload[2]
			params = payload[3:]
			self.updateDevice(address, vendor=vendor)

		if vendor == CEC_VENDOR_LG and address == 0 and cmd in (0x89, 0xA0):
			return self.handleLGVendorCommand(address, params)
		if vendor == CEC_VENDOR_PANASONIC and address == 0:
			return self.handlePanasonicVendorCommand(address, cmd, params)
		if vendor == CEC_VENDOR_SAMSUNG and cmd == 0xA0 and len(params) >= 1 and params[0] == 0x23:
			self.sendRawMessage(address, 0xA0, (0x00, 0x00, 0xF0, 0x24, 0x00, 0x80))
			self.CECwritedebug("[HdmiCec] Samsung vendor handshake acknowledged", True)
			return True
		return False

	def handleLGVendorCommand(self, address, params):
		if not params:
			return False
		if params[0] == 0x01:
			self.sendRawMessage(address, 0x89, (0x02, 0x05))
			self.CECwritedebug("[HdmiCec] LG Simplink init acknowledged", True)
			return True
		if params[0] == 0x03:
			self.CECwritedebug("[HdmiCec] LG Simplink power-on request", True)
			if config.hdmicec.handle_tv_wakeup.value != "disabled":
				self.wakeup()
			self.sendMessage(address, "poweractive" if self.isReceiverActive() else "powerinactive")
			if self.isReceiverActive() and config.hdmicec.report_active_source.value:
				self.sendMessage(0, "sourceactive")
			return True
		if params[0] == 0x04:
			self.sendRawMessage(address, 0x89, (0x05, eHdmiCEC.getInstance().getDeviceType()))
			if self.isReceiverActive() and self.activesource:
				self.sendMessage(address, "poweractive")
			self.CECwritedebug("[HdmiCec] LG Simplink connect request acknowledged", True)
			return True
		if params[0] in (0x0B, 0xA0):
			self.sendMessage(address, "poweractive" if self.isReceiverActive() else "powerinactive")
			return True
		return False

	def handlePanasonicVendorCommand(self, address, cmd, params):
		if cmd == 0x89 and len(params) >= 2 and params[0] == 0x10 and params[1] == 0x01:
			self.sendRawMessage(address, 0x89, (0x10, 0x02, 0xFF, 0xFF, 0x00, 0x05, 0x05, 0x45, 0x55, 0x5C, 0x58, 0x32))
			self.CECwritedebug("[HdmiCec] Panasonic Viera Link capabilities sent", True)
			return True
		if cmd == 0xA0 and len(params) >= 2 and params[0] == 0x20:
			if params[1] == 0x00:
				self.tv_powerstate = "on"
			elif params[1] == 0x01:
				self.tv_powerstate = "standby"
			return True
		return False

	def messageReceived(self, message):
		if config.hdmicec.enabled.value:
			checkstate = self.stateTimer.isActive()
			cmd = message.getCommand()
			data, length = self.getMessageData(message)
			ctrl0 = message.getControl0()
			ctrl1 = message.getControl1()
			ctrl2 = message.getControl2()
			address = message.getAddress()
			cmdReceived = (config.hdmicec.commandline.value and self.cmdWaitTimer.isActive())
			if config.hdmicec.debug.value:
				if cmdReceived:
					self.CECdebug("Rx", address, cmd, data, length, cmdReceived)
				else:
					self.debugRx(address, length, cmd, data)

			# // workaround for wrong address vom driver (e.g. hd51, message comes from tv -> address is only sometimes 0, dm920, same tv -> address is always 0)
			if address > 15:
				self.CECwritedebug("[HdmiCec] workaround for wrong address active", True)
				address = 0
			# //
			active = False
			if (self.tvWakeupInitiated and self.tvPowerStatusPolling and address == 0 and cmd not in (0x36, 0x90) and
				not self.tvPowerStatusActivityHandled):
				self.tvPowerStatusActivityHandled = True
				self.scheduleActiveSourceReannouncement("TV CEC activity received without power-on confirmation")

			match cmd:
				case 0x00:  # feature abort
					if length == 0:  # only polling message ( it's same as ping )
						self.CECwritedebug("[HdmiCec] received polling message", True)
					elif length >= 2 and ctrl0 == 0x44:
						key = self.lastUserControlKeys.pop(address, None)
						if address == self.volumeForwardingDestination and key in (0x41, 0x42, 0x43):
							self.CECwritedebug(f"[HdmiCec] volume forwarding not supported by device {address:02x} (key {key:02x}, reason {ctrl1:02x})", True)
							self.volumeForwardingEnabled = False
							self._clearVolumeForwardingState()
						else:
							keyText = f"{key:02x}" if key is not None else "unknown"
							self.CECwritedebug(f"[HdmiCec] user control rejected by device {address:02x} (key {keyText}, reason {ctrl1:02x}); volume forwarding unchanged", True)
				case 0x46:  # request name
					self.sendMessage(address, "osdname")
				case 0x47 if length:  # set osd name
					self.updateDevice(address, name=data[:length].strip("\x00"))
				case 0x7e | 0x72 if length and ctrl0 in (0, 1):  # system audio mode status
					self.audio_system_present = address == 5 or self.audio_system_present
					self.system_audio_mode = ctrl0 == 1
					self.updateVolumeForwardingState(config.hdmicec.volume_forwarding.value)
					if self.system_audio_mode:
						self.systemAudioModeRequestCounter = 0
						self.systemAudioModeMessages = []
						if self.systemAudioModeTimer.isActive():
							self.systemAudioModeTimer.stop()
					elif address == 5:
						self.scheduleSystemAudioModeRequest(reset=True)
				case 0x71:  # give audio status
					if address == 5:
						self.sendMessage(address, "audiostatus")
				case 0x1a:  # give deck status
					self.sendMessage(address, "deckstatus")
				case 0x8f:  # request power status
					self.sendMessage(address, "poweractive" if self.isReceiverActive() else "powerinactive")
				case 0x9f:  # get cec version
					self.sendMessage(address, "cecversion")
				case 0x91:  # get menu language
					self.sendMessage(address, "menulanguage")
				case 0xa5:  # give features
					self.sendMessage(address, "reportfeatures")
				case 0x83:  # request address
					self.sendMessage(address, "reportaddress")
				case 0x85:  # request active source
					if self.isReceiverActive() and config.hdmicec.report_active_source.value and self.activesource:
						self.sendMessage(address, "sourceactive")
				case 0x8c:  # request vendor id
					self.sendMessage(address, "vendorid")
				case 0x87 if length >= 3:  # device vendor id
					vendor = (ctrl0 << 16) | (ctrl1 << 8) | ctrl2
					self.updateDevice(address, vendor=vendor)
				case 0x8d:  # menu request
					if ctrl0 == 1:  # query
						if not self.isReceiverActive():
							self.sendMessage(address, "menuinactive")
						else:
							self.sendMessage(address, "menuactive")
				case 0x90 if address == 0:  # report power state from the TV
					if ctrl0 == 0:
						self.tvStandbyWakeGuardUntil = 0.0
						self.tv_powerstate = "on"
					elif ctrl0 == 1:
						self.tv_powerstate = "standby"
					elif ctrl0 == 2:
						self.tv_powerstate = "get_on"
					elif ctrl0 == 3:
						self.tv_powerstate = "get_standby"
					wakeupPolling = self.tvPowerStatusPolling
					if wakeupPolling and ctrl0 == 0:
						self.confirmTvWakeup()
					elif not wakeupPolling and ctrl0 in (0, 1):
						self.setTvStatePending(False)
					if wakeupPolling:
						self.CECwritedebug(f"[HdmiCec] TV power status during wakeup: {self.tv_powerstate}", True)
					elif checkstate and not self.firstrun:
						self.checkTVstate("powerstate")
					elif self.firstrun and not config.hdmicec.handle_deepstandby_events.value:
						self.firstrun = False
					else:
						self.checkTVstate()
				case 0x36 if address == 0:  # handle standby request from the tv
					if self.tvStandbyWakeGuardActive():
						self.CECwritedebug("[HdmiCec] ignore TV standby during receiver wakeup transition", True)
					else:
						if config.hdmicec.handle_tv_standby.value != "disabled":
							self.handleTVRequest("tvstandby")
						self.checkTVstate("tvstandby")
				case 0x80 if length >= 4:  # routing changed
					ctrl3 = message.getControl3()
					oldaddress = ctrl0 * 256 + ctrl1
					newaddress = ctrl2 * 256 + ctrl3
					ouraddress = eHdmiCEC.getInstance().getPhysicalAddress()
					active = (newaddress == ouraddress)
					self.activesource = active
					if active and not self.tvPowerStatusPolling:
						self.setTvStatePending(False)
					hexstring = f"{oldaddress:04x}"
					oldaddress = hexstring[0] + "." + hexstring[1] + "." + hexstring[2] + "." + hexstring[3]
					hexstring = f"{newaddress:04x}"
					newaddress = hexstring[0] + "." + hexstring[1] + "." + hexstring[2] + "." + hexstring[3]
					self.CECwritedebug(f"[HdmiCec] routing has changed... from '{oldaddress}' to '{newaddress}' (to our address: {active})", True)
				case 0x81 if length >= 2:  # routing information from a CEC switch
					newaddress = ctrl0 * 256 + ctrl1
					ouraddress = eHdmiCEC.getInstance().getPhysicalAddress()
					active = (newaddress == ouraddress)
					self.activesource = active
					if active and not self.tvPowerStatusPolling:
						self.setTvStatePending(False)
					hexstring = f"{newaddress:04x}"
					newaddress = hexstring[0] + "." + hexstring[1] + "." + hexstring[2] + "." + hexstring[3]
					self.CECwritedebug(f"[HdmiCec] routing information received for '{newaddress}' (to our address: {active})", True)
				case 0x86 | 0x82 if length >= 2:  # set streaming path, active source changed
					newaddress = ctrl0 * 256 + ctrl1
					ouraddress = eHdmiCEC.getInstance().getPhysicalAddress()
					active = (newaddress == ouraddress)
					if checkstate or self.activesource != active:
						if checkstate:
							txt = "our receiver is active source"
						else:
							txt = "active source"
							if cmd == 0x86:
								txt = "streaming path"
							txt += " has changed... to our address"
						self.CECwritedebug(f"[HdmiCec] {txt}: {active}", True)
					self.activesource = active
					if active and not self.tvPowerStatusPolling:
						self.setTvStatePending(False)
					if not checkstate:
						if cmd == 0x86 and self.isReceiverActive() and self.activesource:
							self.sendMessage(address, "sourceactive")
							if config.hdmicec.report_active_menu.value:
								self.sendMessage(0, "menuactive")
						if config.hdmicec.handle_tv_input.value != "disabled":
							self.handleTVRequest("activesource")
						self.checkTVstate("changesource")
					else:
						self.checkTVstate("activesource")
				case 0x84 if length >= 3:  # report physical address
					physical = (ctrl0 << 8) | ctrl1
					self.updateDevice(address, physical=physical, device_type=ctrl2)
					if address == 5 or ctrl2 == 5:
						self.audio_system_present = True
						if config.hdmicec.volume_forwarding.value:
							self.sendMessage(5, "givesystemaudiostatus")
							self.scheduleSystemAudioModeRequest()
					if self.getDeviceVendor(address) == CEC_VENDOR_UNKNOWN:
						self.sendMessage(address, "vendorrequest")
				case 0x89 | 0x8A | 0x8B | 0xA0:
					self.handleVendorCommand(address, cmd, data, length)

			# handle wakeup requests from the tv
			wakeup = False
			if address == 0 and cmd == 0x44 and ctrl0 in (64, 109):  # handle wakeup from tv hdmi-cec menu (e.g. panasonic tv apps, viera link)
				wakeup = True
			elif not checkstate and config.hdmicec.handle_tv_wakeup.value != "disabled":
				if address == 0:
					activity_ignore_commands = (0x00, 0x83, 0x87, 0x8c, 0x8f, 0x90)
					if ((cmd == 0x04 and config.hdmicec.handle_tv_wakeup.value == "wakeup") or
						(cmd == 0x85 and config.hdmicec.handle_tv_wakeup.value == "sourcerequest") or
						(cmd == 0x46 and config.hdmicec.handle_tv_wakeup.value == "osdnamerequest") or
						(cmd not in activity_ignore_commands and cmd != 0x36 and config.hdmicec.handle_tv_wakeup.value == "activity")):
						wakeup = True
					elif cmd == 0x84 and config.hdmicec.handle_tv_wakeup.value == "tvreportphysicaladdress":
						if (ctrl0 * 256 + ctrl1) == 0 and ctrl2 == 0:
							wakeup = True
				if (cmd == 0x80 and config.hdmicec.handle_tv_wakeup.value == "routingrequest") or (cmd == 0x86 and config.hdmicec.handle_tv_wakeup.value == "streamrequest"):
					if active:
						wakeup = True
			if wakeup:
				self.wakeup()

	def sendMessage(self, address, message, immediate=False):
		if config.hdmicec.enabled.value:
			cmd = 0
			data = b""
			match message:
				case "activesourcesequence":
					self.startActiveSourceSequence()
					return
				case "tvwakeupsequence":
					self.startTvWakeupSequence()
					return
				case "volumeup":
					self.sendVolumeKey(0x41)
					return
				case "volumedown":
					self.sendVolumeKey(0x42)
					return
				case "volumemute":
					self.sendVolumeKey(0x43)
					return
				case "wakeup":
					cmd = 0x04
				case "textviewon":
					cmd = 0x0d
				case "sourceactive":
					address = 0x0f  # use broadcast address
					cmd = 0x82
					physicaladdress = eHdmiCEC.getInstance().getPhysicalAddress()
					data = pack("BB", int(physicaladdress / 256), int(physicaladdress % 256))
				case "requestactivesource":
					address = 0x0f  # use broadcast address
					cmd = 0x85
				case "setstreampath":
					address = 0x0f  # use broadcast address
					cmd = 0x86
					physicaladdress = eHdmiCEC.getInstance().getPhysicalAddress()
					data = pack("BB", int(physicaladdress / 256), int(physicaladdress % 256))
				case "standby":
					cmd = 0x36
				case "sourceinactive":
					physicaladdress = eHdmiCEC.getInstance().getPhysicalAddress()
					cmd = 0x9d
					data = pack("BB", int(physicaladdress / 256), int(physicaladdress % 256))
				case "menuactive":
					cmd = 0x8e
					data = pack("B", 0x00)
				case "menuinactive":
					cmd = 0x8e
					data = pack("B", 0x01)
				case "menulanguage":
					cmd = 0x32
					data = b"eng"
				case "givesystemaudiostatus":
					cmd = 0x7d
				case "audiostatus":
					cmd = 0x7a
					data = pack("B", 0x00)
				case "deckstatus":
					cmd = 0x1b
					data = pack("B", 0x20 if self.tv_vendor == CEC_VENDOR_LG else 0x1f)
				case "setsystemaudiomode":
					cmd = 0x70
					physicaladdress = eHdmiCEC.getInstance().getPhysicalAddress()
					data = pack("BB", int(physicaladdress / 256), int(physicaladdress % 256))
				case "activatesystemaudiomode":
					cmd = 0x72
					data = pack("B", 0x01)
				case "deactivatesystemaudiomode":
					cmd = 0x72
					data = pack("B", 0x00)
				case "osdname":
					cmd = 0x47
					data = getCecOsdName().encode(encoding='utf-8', errors='strict')
				case "poweractive":
					cmd = 0x90
					data = pack("B", 0x00)
				case "powerinactive":
					cmd = 0x90
					data = pack("B", 0x01)
				case "reportaddress":
					address = 0x0f  # use broadcast address
					cmd = 0x84
					physicaladdress = eHdmiCEC.getInstance().getPhysicalAddress()
					devicetype = eHdmiCEC.getInstance().getDeviceType()
					data = pack("BBB", int(physicaladdress / 256), int(physicaladdress % 256), devicetype)
				case "givephysicaladdress":
					cmd = 0x83
				case "vendorid":
					cmd = 0x87
					data = self.vendorPayload(self.getAdvertisedVendor(address))
				case "vendorrequest":
					cmd = 0x8c
				case "cecversion":
					cmd = 0x9e
					data = pack("B", 0x06)
				case "reportfeatures":
					cmd = 0xa6
					data = pack("BBBB", 0x06, self.deviceTypeFeature(), 0x00, 0x00)
				case "keypoweron":
					cmd = 0x44
					data = pack("B", 0x6d)
				case "keypoweroff":
					cmd = 0x44
					data = pack("B", 0x6c)
				case "keyrelease":
					cmd = 0x45
				case "powerstate":
					cmd = 0x8f
			if cmd:
				if immediate or config.misc.DeepStandby.value or not config.hdmicec.minimum_send_interval.value:  # no delay for messages before go in to deep-standby
					if config.hdmicec.debug.value:
						self.debugTx(address, cmd, data)
					self.sendCecMessage(address, cmd, data)
				else:
					self.queue.append((address, cmd, data))
					if not self.wait.isActive():
						self.wait.start(config.hdmicec.minimum_send_interval.value, True)

	def sendCmd(self):
		if not config.hdmicec.enabled.value:
			self.queue = []
			return
		if len(self.queue):
			(address, cmd, data) = self.queue.pop(0)
			if config.hdmicec.debug.value:
				self.debugTx(address, cmd, data)
			self.sendCecMessage(address, cmd, data)
			self.wait.start(config.hdmicec.minimum_send_interval.value, True)

	def sendMessages(self, messages):
		self.firstrun = False
		self.queue = []
		self.sendMessagesIsActive(True)
		sendCnt = 0
		for send in messages:
			address = send[0]
			message = send[1]
			skipActiveSourceWorkaround = (
				self.what == "on" and
				(self.repeatCounter > 0 or self.activesource) and
				(message == "standby" or
					(message == "wakeup" and not config.hdmicec.control_tv_wakeup.value) or
					(message == "activesourcesequence" and self.activesource))
			)
			if skipActiveSourceWorkaround:
				continue
			self.sendMessage(address, message)
			sendCnt += 1
		if sendCnt:
			self.repeatTimer.start((config.hdmicec.minimum_send_interval.value * (len(messages) + 1) + self.sendSlower()), True)
		if self.what == "on":
			self.scheduleSystemAudioModeRequest()

	def repeatMessages(self):
		if len(self.queue) or self.activeSourceTimer.isActive() or self.tvPowerStatusPolling:
			self.repeatTimer.start(1000, True)
		elif self.firstrun:
			if self.stateTimer.isActive():
				self.repeatTimer.start(1000, True)
			elif self.shouldBroadcastStandby():
				self.messages = self.messagesWithBroadcastStandby(self.messages)
				self.sendMessages(self.messages)
			else:
				self.sendMessages(self.messages)
		elif self.repeatCounter < config.hdmicec.messages_repeat.value and (self.what == "on" or (config.hdmicec.messages_repeat_standby.value and self.what == "standby")):
			self.repeatCounter += 1
			self.sendMessages(self.messages)
		else:
			self.repeatCounter = 0
			self.checkTVstate(self.what)

	def sendSlower(self):
		if config.hdmicec.messages_repeat.value and self.repeatCounter != config.hdmicec.messages_repeat.value:
			return config.hdmicec.messages_repeat_slowdown.value * (self.repeatCounter or 1)
		return 0

	def shouldBroadcastStandby(self):
		return (
			self.allowBroadcastStandby and
			self.what == "standby" and
			config.hdmicec.control_tv_standby.value and
			config.hdmicec.tv_standby_notinputactive.value
		)

	def messagesWithBroadcastStandby(self, messages):
		messages = list(messages)
		if (0x0f, "standby") not in messages:
			self.CECwritedebug("[HdmiCec] add broadcast standby to ensure TV standby", True)
			messages.append((0x0f, "standby"))
		return messages

	def wakeupMessages(self):
		if not config.hdmicec.enabled.value:
			return
		self.startupPending = False
		self.handleTimerStop()
		if self.tv_skip_messages:
			self.tv_skip_messages = False
			self.CECwritedebug("[HdmiCec] Skip turning on TV", True)
		elif self.checkifPowerupWithoutWakingTv() == "True":
			self.CECwritedebug("[HdmiCec] Skip waking TV, found 'True' in '/tmp/powerup_without_waking_tv.txt' (usually written by openWebif)", True)
		else:
			if config.hdmicec.enabled.value:
				self.startTvStandbyWakeGuard()
				self.messages = []
				self.what = "on"
				self.repeatCounter = 0
				if config.hdmicec.workaround_activesource.value and config.hdmicec.report_active_source.value and not self.activesource and self.tv_powerstate == "on":
					# Some tv devices don't switch to the correct hdmi port if a another hdmi port active.  The workaround is to switch the tv off and on.
					self.messages.append((0, "standby"))
					if not config.hdmicec.control_tv_wakeup.value:
						self.messages.append((0, "wakeup"))
					#
				if config.hdmicec.control_tv_wakeup.value:
					self.messages.append((0, "tvwakeupsequence"))
				if config.hdmicec.report_active_source.value:
					self.messages.append((0, "activesourcesequence"))
				elif config.hdmicec.report_active_menu.value:
					if self.activesource:
						self.messages.append((0, "sourceactive"))
					self.messages.append((0, "menuactive"))

				if config.hdmicec.control_receiver_wakeup.value:
					self.messages.append((5, "keypoweron"))
					self.messages.append((5, "setsystemaudiomode"))

				if self.firstrun:  # Wait for tv state and another messages on first start.
					self.repeatTimer.start(1000, True)
				else:
					self.sendMessages(self.messages)
				self.scheduleSystemAudioModeRequest(reset=True)

			if isfile("/usr/script/TvOn.sh"):
				Console().ePopen("/usr/script/TvOn.sh &")

	def standbyMessages(self, allowBroadcast=True):
		if not config.hdmicec.enabled.value:
			return
		self.handleTimerStop()
		self.stopTvWakeupSequence()
		self.stopTvPowerStatusPolling()
		self.stopActiveSourceSequence()
		self.tvStandbyWakeGuardUntil = 0.0
		self.allowBroadcastStandby = allowBroadcast
		if self.tv_skip_messages:
			self.tv_skip_messages = False
			self.CECwritedebug("[HdmiCec] Skip turning off TV", True)
		elif config.hdmicec.control_tv_standby.value and not config.hdmicec.tv_standby_notinputactive.value and not self.sendMessagesIsActive() and not self.activesource and "on" in self.tv_powerstate:
			self.CECwritedebug("[HdmiCec] Skip turning off TV - config: tv has another input active", True)
		else:
			if config.hdmicec.enabled.value:
				self.messages = []
				self.what = "standby"
				self.setTvStatePending(False)
				self.repeatCounter = 0
				if config.hdmicec.control_tv_standby.value:
					self.messages.append((0, "standby"))
				else:
					if config.hdmicec.report_active_source.value:
						self.messages.append((0, "sourceinactive"))
					if config.hdmicec.report_active_menu.value:
						self.messages.append((0, "menuinactive"))

				if config.hdmicec.control_receiver_standby.value:
					self.messages.append((5, "keypoweroff"))
					self.messages.append((5, "standby"))

				if self.firstrun:  # Wait for TV state and startup messages on first start.
					self.CECwritedebug("[HdmiCec] send first standby immediately and confirm after initial CEC startup has settled", True)
					for address, message in self.messages:
						self.sendMessage(address, message)
					self.repeatTimer.start(1000, True)
				else:
					if self.shouldBroadcastStandby():
						self.messages = self.messagesWithBroadcastStandby(self.messages)
					self.sendMessages(self.messages)

			if isfile("/usr/script/TvOff.sh"):
				Console().ePopen("/usr/script/TvOff.sh &")

	def sendMessagesIsActive(self, stopMessages=False):
		if stopMessages:
			active = False
			if self.wait.isActive():
				self.wait.stop()
				active = True
			if self.repeatTimer.isActive():
				self.repeatTimer.stop()
				active = True
			if self.stateTimer.isActive():
				self.stateTimer.stop()
				active = True
			if self.systemAudioModeTimer.isActive():
				self.systemAudioModeTimer.stop()
				active = True
			self.systemAudioModeMessages = []
			if self.stopTvWakeupSequence():
				active = True
			if self.stopTvPowerStatusPolling():
				active = True
			if self.stopActiveSourceSequence():
				active = True
			return active
		else:
			return self.repeatTimer.isActive() or self.stateTimer.isActive() or self.activeSourceTimer.isActive() or self.tvWakeupTimer.isActive() or self.tvPowerStatusPolling

	def stateTimeout(self):
		self.CECwritedebug("[HdmiCec] timeout for check TV state!", True)
		if "on" in self.tv_powerstate:
			self.checkTVstate("activesource")
		elif self.tv_powerstate == "unknown":  # No response from tv - another input active? -> check if powered on.
			self.checkTVstate("getpowerstate")
		elif self.firstrun and not config.hdmicec.handle_deepstandby_events.value:
			self.firstrun = False
			self.setTvStatePending(False)
		else:
			self.setTvStatePending(False)

	def checkTVstate(self, state=""):
		if self.stateTimer.isActive():
			self.stateTimer.stop()

		timeout = 3000
		need_active_source = config.hdmicec.control_tv_standby.value and not config.hdmicec.tv_standby_notinputactive.value
		if "source" in state:
			self.tv_powerstate = "on"
			if self.activesource and not self.tvPowerStatusPolling:
				self.setTvStatePending(False)
			if state == "activesource" and self.what == "on" and config.hdmicec.report_active_source.value and not self.activesource and not self.firstrun:  # last try for switch to correct input
				self.startActiveSourceSequence()
			if self.firstrun and not config.hdmicec.handle_deepstandby_events.value:
				self.firstrun = False
		elif state == "tvstandby":
			self.activesource = False
			self.tv_powerstate = "standby"
			self.setTvStatePending(False)
		elif state == "firstrun" and ((not config.hdmicec.handle_deepstandby_events.value and (need_active_source or config.hdmicec.report_active_menu.value)) or config.hdmicec.check_tv_state.value or config.hdmicec.workaround_activesource.value):
			self.setTvStatePending(True)
			self.stateTimer.start(timeout, True)
			self.sendMessage(0, "requestactivesource")
		elif state == "firstrun" and not config.hdmicec.handle_deepstandby_events.value:
			self.firstrun = False
			self.setTvStatePending(False)
		elif state == "firstrun":
			self.setTvStatePending(False)
		elif config.hdmicec.check_tv_state.value or "powerstate" in state:
			if state == "getpowerstate" or state in ("on", "standby"):
				self.activesource = False
				if state in ("on", "standby"):
					self.tv_powerstate = "unknown"
				else:
					self.tv_powerstate = "getpowerstate"
				self.setTvStatePending(True)
				self.stateTimer.start(timeout, True)
				self.sendMessage(0, "powerstate")
			elif state == "powerstate" and self.what == "standby":
				self.CECwritedebug("[HdmiCec] Skip active source check while standby messages are active", True)
			elif state == "powerstate" and "on" in self.tv_powerstate:
				self.setTvStatePending(True)
				self.stateTimer.start(timeout, True)
				self.sendMessage(0, "requestactivesource")
		else:
			if state == "on" and need_active_source:
				self.activesource = False
				self.tv_powerstate = "unknown"
				self.setTvStatePending(True)
				self.stateTimer.start(timeout, True)
				self.sendMessage(0, "requestactivesource")
			elif state == "standby" and config.hdmicec.control_tv_standby.value:
				self.activesource = False
				self.tv_powerstate = "standby"
				self.setTvStatePending(False)

	def handleTimerStop(self, reset=False):
		if reset:
			self.tv_skip_messages = False
		if self.handleTimer.isActive():
			self.handleTimer.stop()
			if len(self.handleTimer.callback):
				target = "standby"
				if "deep" in str(self.handleTimer.callback[0]):
					target = "deep " + target
				self.CECwritedebug(f"[HdmiCec] stopping Timer to {target}", True)

	def handleTVRequest(self, request):
		if (request == "activesource" and self.activesource) or (self.tv_lastrequest == "tvstandby" and request == "activesource" and self.handleTimer.isActive()):
			self.handleTimerStop(True)
		elif ((request == self.tv_lastrequest or self.tv_lastrequest == "tvstandby") and self.handleTimer.isActive()) or (request == "activesource" and not self.activesource and self.sendMessagesIsActive()):
			return
		else:
			self.handleTimerStop(True)
			self.tv_lastrequest = request

			standby = deepstandby = False
			if config.hdmicec.handle_tv_standby.value != "disabled" and request == "tvstandby":
				self.tv_skip_messages = False
				if config.hdmicec.handle_tv_standby.value == "standby":
					standby = True
				elif config.hdmicec.handle_tv_standby.value == "deepstandby":
					deepstandby = True
			elif config.hdmicec.handle_tv_input.value != "disabled" and request == "activesource":
				self.tv_skip_messages = True
				if config.hdmicec.handle_tv_input.value == "standby":
					standby = True
				elif config.hdmicec.handle_tv_input.value == "deepstandby":
					deepstandby = True

			if standby and Screens.Standby.inStandby:
				self.tv_skip_messages = False
				return
			elif standby or deepstandby:
				while len(self.handleTimer.callback):
					self.handleTimer.callback.pop()

			if standby:
				if config.hdmicec.handle_tv_delaytime.value:
					self.handleTimer.callback.append(self.standby)
					self.handleTimer.startLongTimer(config.hdmicec.handle_tv_delaytime.value)
					self.CECwritedebug(f"[HdmiCec] starting Timer to standby in {config.hdmicec.handle_tv_delaytime.value} s", True)
				else:
					self.standby()
			elif deepstandby:
				if config.hdmicec.handle_tv_delaytime.value:
					self.handleTimer.callback.append(self.deepstandby)
					self.handleTimer.startLongTimer(config.hdmicec.handle_tv_delaytime.value)
					self.CECwritedebug(f"[HdmiCec] starting Timer to deep standby in {config.hdmicec.handle_tv_delaytime.value} s", True)
				else:
					self.deepstandby()

	def deepstandby(self):
		import NavigationInstance
		now = time()
		recording = NavigationInstance.instance.getRecordingsCheckBeforeActivateDeepStandby()
		rectimer = abs(NavigationInstance.instance.RecordTimer.getNextRecordingTime() - now) <= 900 or NavigationInstance.instance.RecordTimer.getStillRecording() or abs(NavigationInstance.instance.RecordTimer.getNextZapTime() - now) <= 900
		scheduler = abs(NavigationInstance.instance.Scheduler.getNextPowerManagerTime() - now) <= 900 or NavigationInstance.instance.Scheduler.isProcessing(exceptTimer=0) or not NavigationInstance.instance.Scheduler.isAutoDeepstandbyEnabled()
		if recording or rectimer or scheduler:
			self.CECwritedebug(f"[HdmiCec] go not into deepstandby... recording={recording}, rectimer={rectimer}, scheduler={scheduler}", True)
			self.standby()
		else:
			from Screens.InfoBar import InfoBar
			if InfoBar and InfoBar.instance:
				self.CECwritedebug("[HdmiCec] go into deepstandby...", True)
				InfoBar.instance.openInfoBarSession(Screens.Standby.TryQuitMainloop, 1)

	def standby(self):
		if not Screens.Standby.inStandby:
			import NavigationInstance
			NavigationInstance.instance.skipWakeup = True
			from Screens.InfoBar import InfoBar
			if InfoBar and InfoBar.instance:
				self.CECwritedebug("[HdmiCec] go into standby...", True)
				InfoBar.instance.openInfoBarSession(Screens.Standby.Standby)

	def wakeup(self):
		if config.hdmicec.workaround_turnbackon.value and self.standbytime > time():
			self.CECwritedebug(f"[HdmiCec] ignore wakeup for {int(self.standbytime - time())} seconds ...", True)
			return
		self.standbytime = 0
		self.handleTimerStop(True)
		if Screens.Standby.inStandby:
			self.CECwritedebug("[HdmiCec] wake up...", True)
			Screens.Standby.inStandby.Power()

	def onLeaveStandby(self):
		self.wakeupMessages()

	def onEnterStandby(self, configElement):
		self.startupPending = False
		self.standbytime = time() + config.hdmicec.workaround_turnbackon.value
		Screens.Standby.inStandby.onClose.append(self.onLeaveStandby)
		self.standbyMessages()

	def onEnterDeepStandby(self, configElement):
		if config.hdmicec.enabled.value and config.hdmicec.handle_deepstandby_events.value:
			self.standbyMessages(allowBroadcast=False)
			if config.hdmicec.control_tv_standby.value:
				self.sendMessage(0x0f, "standby")
				sleep(max(config.hdmicec.minimum_send_interval.value, 250) / 1000.0)

	def configEnabled(self, configElement):
		eHdmiCEC.getInstance().setReportActiveMenu(config.hdmicec.report_active_menu.value)
		eHdmiCEC.getInstance().setEnabled(config.hdmicec.enabled.value)
		if config.hdmicec.enabled.value:
			self.setFixedPhysicalAddress(config.hdmicec.fixed_physical_address.value)
		else:
			self.sendMessagesIsActive(True)
			self.queue = []
			self.messages = []
			self.lastUserControlKeys.clear()
			self.handleTimerStop(reset=True)
			self.activesource = False
			self.setTvStatePending(False)
		self.configVolumeForwarding(configElement)
		tvstate = Screens.Standby.TVinStandby
		if tvstate is not None:
			tvstate.hdmicec_instance = self
			tvstate.hdmicec_ok = config.hdmicec.enabled.value
			tvstate.hdmicec_pending = config.hdmicec.enabled.value and self.tv_state_pending

	def configVolumeForwarding(self, configElement):
		self.updateVolumeForwardingState()
		if self.volumeForwardingEnabled:
			self.sendMessage(5, "vendorrequest")
			self.sendMessage(5, "givesystemaudiostatus")
			self.scheduleSystemAudioModeRequest()

	def configReportActiveMenu(self, configElement):
		if self.old_configReportActiveMenu == config.hdmicec.report_active_menu.value:
			return
		self.old_configReportActiveMenu = config.hdmicec.report_active_menu.value
		eHdmiCEC.getInstance().setReportActiveMenu(config.hdmicec.report_active_menu.value)
		if config.hdmicec.report_active_menu.value:
			if self.activesource:
				self.sendMessage(0, "sourceactive")
			self.sendMessage(0, "menuactive")
		else:
			self.sendMessage(0, "menuinactive")

	def configTVstate(self, configElement):
		if self.old_configTVstate == (config.hdmicec.check_tv_state.value or (config.hdmicec.tv_standby_notinputactive.value and config.hdmicec.control_tv_standby.value)):
			return
		self.old_configTVstate = config.hdmicec.check_tv_state.value or (config.hdmicec.tv_standby_notinputactive.value and config.hdmicec.control_tv_standby.value)
		if not self.sendMessagesIsActive() and self.old_configTVstate:
			self.sendMessage(0, "powerstate")
			self.sendMessage(0, "requestactivesource")

	def keyEvent(self, keyCode, keyEvent):
		if not self.volumeForwardingEnabled:
			return
		cmd = 0
		address = self.volumeForwardingDestination
		data = b""
		if keyEvent in (0, 2):
			if keyCode == self.KEY_VOLUP:
				cmd = 0x44
				data = pack("B", 0x41)
			elif keyCode == self.KEY_VOLDOWN:
				cmd = 0x44
				data = pack("B", 0x42)
			elif keyCode == self.KEY_VOLMUTE:
				cmd = 0x44
				data = pack("B", 0x43)
		elif keyEvent == 1 and keyCode in (self.KEY_VOLMUTE, self.KEY_VOLDOWN, self.KEY_VOLUP):
			cmd = 0x45
		if cmd:
			if config.hdmicec.debug.value:
				self.debugTx(address, cmd, data)
			self.sendCecMessage(self.volumeForwardingDestination, cmd, data)
			return 1
		else:
			return 0

	def debugTx(self, address, cmd, data):
		txt = self.now(True) + self.opCode(cmd, True) + " " + f"{cmd:02X}" + " "
		tmp = ""
		payload = self.dataBytes(data, len(data))
		if payload:
			if cmd in [0x32, 0x47]:
				for item in payload:
					tmp += chr(item)
			else:
				for item in payload:
					tmp += f"{item:02X}" + " "
		tmp += 48 * " "
		self.CECwritedebug(txt + tmp[:48] + f"[0x{address:02X}]")

	def debugRx(self, address, length, cmd, data):
		payload = self.dataBytes(data, length)
		txt = self.now() + self.opCode(cmd) + f" {cmd:02X} "
		txt += " ".join(f"{item:02X}" for item in payload)
		if payload:
			txt += " "
		txt += f"[from {address:02X} {CECaddr.get(address, UNKNOWN)}"
		vendor = self.getDeviceVendor(address)
		if vendor:
			txt += f", {self.vendorName(vendor)}"
		txt += "]"
		if cmd == 0x87 and len(payload) >= 3:
			vendor = (payload[0] << 16) | (payload[1] << 8) | payload[2]
			txt += f" vendor={self.vendorName(vendor)} (0x{vendor:06X})"
		elif cmd == 0x00 and len(payload) >= 2:
			aborted = CECcmd.get(payload[0], UNKNOWN)
			reason = CECdat.get(0x00, {}).get(payload[1], UNKNOWN)
			txt += f" aborted={aborted} reason={reason}"
		elif cmd in (0x80, 0x81, 0x82, 0x84, 0x86, 0x9D) and len(payload) >= 2:
			txt += f" physical={self.physicalAddressText((payload[0] << 8) | payload[1])}"
			if cmd == 0x80 and len(payload) >= 4:
				txt += f"->{self.physicalAddressText((payload[2] << 8) | payload[3])}"
		elif cmd == 0x9e and payload:
			version = CEC[payload[0]] if payload[0] < len(CEC) else UNKNOWN
			txt += f" version={version}"
		self.CECwritedebug(txt)

	def opCode(self, cmd, out=False):
		send = ">" if out else "<"
		opCode = ""
		if cmd in CECcmd:
			opCode += f"{CECcmd[cmd]}"
		opCode += 30 * " "
		return opCode[:28] + send + " "

	def now(self, out=False, fulldate=False):
		send = "Tx: " if out else "Rx: "
		now = datetime.now()
		if fulldate:
			return send + now.strftime("%d-%m-%Y %H:%M:%S") + 2 * " "
		return send + now.strftime("%H:%M:%S") + 2 * " "

	def sethdmipreemphasis(self):
		f = "/proc/stb/hdmi/preemphasis"
		if fileExists(f):
			if config.hdmicec.preemphasis.value:
				self.CECwritefile(f, "w", "on")
			else:
				self.CECwritefile(f, "w", "off")

	def checkifPowerupWithoutWakingTv(self):
		f = "/tmp/powerup_without_waking_tv.txt"
		# Returns "True" if openWebif function "Power on without TV" has written "True" to this file:
		powerupWithoutWakingTv = (self.CECreadfile(f) or "False") if fileExists(f) else "False"
		# Write "False" to the file so that turning on the TV is only suppressed once
		# (and initially, so that openWebif knows that the image supports this feature).
		self.CECwritefile(f, "w", "False")
		return powerupWithoutWakingTv

	def CECdebug(self, type, address, cmd, data, length, cmdmsg=False):
		txt = f"<{type}:> "
		tmp = f"{address:02X} "
		tmp += f"{cmd:02X} "
		for idx in range(length):
			tmp += f"{self.dataByte(data, idx):02X} "
		if cmdmsg:
			self.CECcmdline(tmp)
			if not config.hdmicec.debug.value:
				return
		txt += f"{tmp.rstrip() + (47 - len(tmp.rstrip())) * ' '} "
		txt += CECaddr.get(address, UNKNOWN)
		if not cmd and not length:
			txt += "<Polling Message>"
		else:
			txt += CECcmd.get(cmd, "<Polling Message>")
			if cmd in (0x07, 0x09, 0x33, 0x34, 0x35, 0x92, 0x93, 0x97, 0x99, 0xA1, 0xA2):
				txt += "<unknown (not implemented yet)>"
			elif cmd == 0x00:
				if length == 2:
					txt += CECcmd.get(self.dataByte(data, 0), UNKNOWN)
					txt += CECdat.get(cmd, "").get(self.dataByte(data, 1), UNKNOWN)
				else:
					txt += WRONG_DATA_LENGTH
			elif cmd in (0x70, 0x80, 0x81, 0x82, 0x84, 0x86, 0x9D):
				if (cmd == 0x80 and length == 4) or (cmd == 0x84 and length == 3) or (cmd not in (0x80, 0x84) and length == 2):
					hexstring = f"{self.dataByte(data, 0) * 256 + self.dataByte(data, 1):04x}"
					txt += f"<{hexstring[0]}.{hexstring[1]}.{hexstring[2]}.{hexstring[3]}>"
					if cmd == 0x80:
						hexstring = f"{self.dataByte(data, 2) * 256 + self.dataByte(data, 3):04x}"
						txt += f"<{hexstring[0]}.{hexstring[1]}.{hexstring[2]}.{hexstring[3]}>"
					elif cmd == 0x84:
						txt += CECdat.get(cmd, "").get(self.dataByte(data, 2), UNKNOWN)
				else:
					txt += WRONG_DATA_LENGTH
			elif cmd in (0x87, 0xA0):
				if length > 2:
					vendor = self.dataByte(data, 0) * 256 * 256 + self.dataByte(data, 1) * 256 + self.dataByte(data, 2)
					txt += f"<{self.vendorName(vendor)} 0x{vendor:06X}>"
					if cmd == 0xA0:
						txt += "<Vendor Specific Data>"
				else:
					txt += WRONG_DATA_LENGTH
			elif cmd in (0x32, 0x47, 0x64, 0x67):
				if length:
					s = 0
					if cmd == 0x64:
						s = 1
						txt += CECdat.get(cmd, "").get(self.dataByte(data, 0), UNKNOWN)
					txt += "<"
					for idx in range(s, length):
						txt += chr(self.dataByte(data, idx))
					txt += ">"
				else:
					txt += WRONG_DATA_LENGTH
			elif cmd == 0x7A:
				if length == 1:
					val = self.dataByte(data, 0)
					txt += "<Audio Mute On>" if val >= 0x80 else "<Audio Mute Off>"
					txt += "<Volume %d>" % (val - 0x80) if val >= 0x80 else "<Volume %d>" % val
				else:
					txt += WRONG_DATA_LENGTH
			elif length:
				txt += CECdat.get(cmd, "").get(self.dataByte(data, 0), UNKNOWN) if cmd in CECdat else ""
			else:
				txt += CECdat.get(cmd, "") if isinstance(CECdat.get(cmd, ""), str) else ""
		self.CECwritedebug(txt)

	def CECwritedebug(self, debugtext, debugprint=False):
		if debugprint and not config.hdmicec.debug.value:
			print(debugtext)
			return
		log_path = config.crash.debug_path.value
		if pathExists(log_path):
			stat = statvfs(log_path)
			disk_free = stat.f_bavail * stat.f_bsize / 1024
			if self.disk_full:
				self.start_log = True
			if not self.disk_full and disk_free < 500:
				print("[HdmiCec] write debug file failed - disk full!")
				self.disk_full = True
				return
			elif not self.disk_full and disk_free < 1000:
				self.disk_full = True
			elif disk_free >= 1000:
				self.disk_full = False
			else:
				return
			now = datetime.now()
			debugfile = pathjoin(log_path, now.strftime("Enigma2-hdmicec-%Y%m%d.log"))
			timestamp = now.strftime("%H:%M:%S.%f")[:-2]
			debugtext = f"{timestamp} {'[   ] ' if debugprint else ''}{debugtext.replace('[HdmiCec] ', '')}\n"
			if self.start_log:
				self.start_log = False
				la = eHdmiCEC.getInstance().getLogicalAddress()
				debugtext = f"{timestamp}  +++  start logging  +++  physical address: {self.getPhysicalAddress()}  -  logical address: {la}  -  device type: {CECaddr.get(la, UNKNOWN)}\n{debugtext}"
			if self.disk_full:
				debugtext += f"{timestamp}  +++  stop logging  +++  disk full!\n"
			self.CECwritefile(debugfile, "a", debugtext)
		else:
			print(f"[HdmiCec] write debug file failed - log path ({log_path}) not found!")

	def CECcmdstart(self, configElement):
		if config.hdmicec.commandline.value:
			self.CECcmdline("start")
		else:
			self.CECcmdline("stop")

	def CECcmdline(self, received=None):
		polltime = 1
		waittime = 3
		if self.cmdPollTimer.isActive():
			self.cmdPollTimer.stop()
		if not config.hdmicec.enabled.value or received in ("start", "stop"):
			self.CECremovefiles((cmdfile, msgfile, errfile))
			if received == "start":
				self.cmdPollTimer.startLongTimer(polltime)
			return
		if received:
			self.CECwritefile(msgfile, "w", received.rstrip().replace(" ", ":") + "\n")
			if self.cmdWaitTimer.isActive():
				self.cmdWaitTimer.stop()
		if self.firstrun or self.sendMessagesIsActive():
			self.cmdPollTimer.startLongTimer(polltime)
			return
		if fileExists(cmdfile):
			files = [cmdfile, errfile]
			if received is None and not self.cmdWaitTimer.isActive():
				files.append(msgfile)
			ceccmd = self.CECreadfile(cmdfile).strip().split(":")
			self.CECremovefiles(files)
			if len(ceccmd) == 1 and not ceccmd[0]:
				e = "Empty input file!"
				self.CECwritedebug(f"[HdmiCec] CECcmdline - error: {e}", True)
				txt = f"{e}\n"
				self.CECwritefile(errfile, "w", txt)
			elif ceccmd[0] in ("help", "?"):
				internaltxt = "  Available internal commands: "
				space = len(internaltxt) * " "
				addspace = False
				for key in sorted(CECintcmd.keys()):
					internaltxt += f"{space if addspace else ''}'{key}' or '{CECintcmd[key]}'\n"
					addspace = True
				txt = "Help for the hdmi-cec command line function\n"
				txt += "-------------------------------------------\n\n"
				txt += "Files:\n"
				txt += f"- Input file to send the hdmi-cec command line: '{cmdfile}'\n"
				txt += f"- Output file for received hdmi-cec messages:   '{msgfile}'\n"
				txt += f"- Error file for hdmi-cec command line errors:  '{errfile}'\n"
				txt += f"- This help file:                               '{hlpfile}'\n\n"
				txt += "Functions:\n"
				txt += f"- Help: Type 'echo help > {cmdfile}' to create this file.\n\n"
				txt += f"- Send internal commands: address:command (e.g. Type 'echo 00:wakeup > {cmdfile}' for wakeup the TV device.)\n"
				txt += f"{internaltxt}\n"
				txt += f"- Send individual commands: address:command:data (e.g. Type 'echo 00:04 > {cmdfile}' for wakeup the TV device.)\n"
				txt += f"  Available individual commands: {cecinfo}\n\n"
				txt += "Info:\n"
				txt += "- Input and error file will removed with send a new command line. Output file will removed if not waiting for a message.\n"
				txt += "  (If the command was accepted successfully, the input file is deleted and no error file exist.)\n"
				txt += f"- Poll time for new command line is {polltime} second. Maximum wait time for one received message is {waittime} seconds after send the hdmi-cec command.\n"
				txt += f"  (After the first incoming message and outside this waiting time no more received messages will be write to '{msgfile}'.)\n"
				txt += "- Address, command and optional data must write as hex values and text for internal command must write exactly!\n\n"
				txt += "End\n"
				self.CECwritefile(hlpfile, "w", txt)
			else:
				try:
					if not ceccmd[0] or (ceccmd[0] and len(ceccmd[0].strip()) > 2):
						raise Exception(f"Wrong address detected - '{ceccmd[0]}'")
					address = int(ceccmd[0] or "0", 16)
					if len(ceccmd) > 1:
						if ceccmd[1] in CECintcmd:
							self.sendMessage(address, CECintcmd[ceccmd[1]])
						elif ceccmd[1] in list(CECintcmd.values()):
							self.sendMessage(address, ceccmd[1])
						else:
							for x in ceccmd[1:]:
								if len(x.strip()) > 2:
									raise Exception(f"Wrong command or incorrect data detected - '{x}'")
							data = b""
							cmd = int(ceccmd[1] or "0", 16)
							if len(ceccmd) > 2:
								for d in ceccmd[2:]:
									data += pack("B", int(d or "0", 16))

							if config.hdmicec.debug.value:
								self.debugTx(address, cmd, data)

							self.sendCecMessage(address, cmd, data)
						self.cmdWaitTimer.startLongTimer(waittime)
				except Exception as e:
					self.CECwritedebug(f"[HdmiCec] CECcmdline - error: {e}", True)
					txt = f"{e}\n"
					self.CECwritefile(errfile, "w", txt)
		self.cmdPollTimer.startLongTimer(polltime)

	def CECreadfile(self, FILE):
		try:
			with open(FILE) as f:
				return f.read()
		except Exception as e:
			self.CECwritedebug(f"[HdmiCec] read file '{FILE}' failed - error: {e}", True)
		return ""

	def CECwritefile(self, FILE, MODE, INPUT):
		try:
			with open(FILE, MODE) as f:
				f.write(INPUT)
		except Exception as e:
			txt = f"[HdmiCec] write file '{FILE}' failed - error: {e}"
			print(txt if "Enigma2-hdmicec-" in FILE else self.CECwritedebug(txt, True))

	def CECremovefiles(self, FILES):
		for f in FILES:
			if fileExists(f):
				try:
					remove(f)
				except Exception as e:
					self.CECwritedebug(f"[HdmiCec] remove file '{f}' failed - error: {e}", True)

	def keyVolUp(self):  # keyVolUp for hbbtv
		if self.volumeForwardingEnabled:
			self.keyEvent(self.KEY_VOLUP, 0)
			self.keyEvent(self.KEY_VOLUP, 1)
			return 1
		else:
			return 0

	def keyVolDown(self):  # keyVolDown for hbbtv
		if self.volumeForwardingEnabled:
			self.keyEvent(self.KEY_VOLDOWN, 0)
			self.keyEvent(self.KEY_VOLDOWN, 1)
			return 1
		else:
			return 0

	def keyVolMute(self):  # keyVolMute for hbbtv
		if self.volumeForwardingEnabled:
			self.keyEvent(self.KEY_VOLMUTE, 0)
			self.keyEvent(self.KEY_VOLMUTE, 1)
			return 1
		else:
			return 0


hdmi_cec = HdmiCec()
