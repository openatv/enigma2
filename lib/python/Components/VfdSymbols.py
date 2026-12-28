from os.path import exists, join
from twisted.internet import threads

from enigma import eTimer, getVFDSymbolsPoll, iPlayableService, iServiceInformation

from Components.config import config
from Components.ParentalControl import parentalControl
from Components.ServiceEventTracker import ServiceEventTracker
from Components.SystemInfo import BoxInfo
import Screens.Standby
from Tools.Directories import fileWriteLine

MODULE_NAME = __name__.split(".")[-1]

BOX_TYPE = BoxInfo.getItem("machinebuild")
MODEL = BoxInfo.getItem("model")


class VFDSymbolsUpdater:
	def __init__(self, session):
		self.session = session
		self.blink = False
		self.led = False
		self.ledConfig = self.findProcFiles()
		self.recMode, self.recPath = self.getRecModes()
		self.onClose = []  # This is needed for ServiceEventTracker
		eventMap = {iPlayableService.evUpdatedInfo: self.evUpdatedInfo}
		if BoxInfo.getItem("GTMediaCombo"):
			self.tunerSymbol = None
			self.tunerLedPrefix = "gtcombo" if BOX_TYPE == "gtcombo" else "gtx"
			eventMap[iPlayableService.evEnd] = self.setTunerSymbol
			if BOX_TYPE == "gtcombo":
				for symbol in ("iptv", "dvbs2"):
					fileWriteLine(join("/sys/class/leds", f"gtcombo::{symbol}", "brightness"), "0", source=MODULE_NAME)
				eventMap[iPlayableService.evStart] = self.evUpdatedInfo
		self.__event_tracker = ServiceEventTracker(screen=self, eventmap=eventMap)
		self.pollTime = getVFDSymbolsPoll()  # In seconds.
		if self.pollTime:
			self.timer = eTimer()
			self.timer.callback.append(self.updateSymbols)
			self.timer.startLongTimer(0)
		if BOX_TYPE == "gtcombo":
			self.evUpdatedInfo()

	def findProcFiles(self):
		ledConfig = {}
		for file in ("symbol_timer", "symbol_dolby_audio", "symbol_epg", "symbol_teletext", "symbol_scrambled", "symbol_hd", "symbol_power", "symbol_pause", "symbol_play", "symbol_parent_rating", "symbol_subtitle", "symbol_smartcard"):
			path = join("/proc/stb/lcd", file)
			if exists(path):
				ledConfig[file] = path
		return ledConfig

	def getRecModes(self):
		if exists("/proc/stb/lcd/symbol_circle"):
			mode = 1
			path = "/proc/stb/lcd/symbol_circle"
		elif BOX_TYPE in ("alphatriple", "gtxcombo", "sf3038") and exists("/proc/stb/lcd/symbol_recording"):
			mode = 2
			path = "/proc/stb/lcd/symbol_recording"
		elif MODEL == "u41" and exists("/proc/stb/lcd/symbol_pvr2"):
			mode = 2
			path = "/proc/stb/lcd/symbol_pvr2"
		elif BOX_TYPE in ("osninopro", "9910lx", "9911lx", "osnino", "osninoplus", "9920lx") and exists("/proc/stb/lcd/powerled"):
			mode = 3
			path = "/proc/stb/lcd/powerled"
		elif BOX_TYPE in ("mbmicrov2", "mbmicro", "e4hd", "e4hdhybrid") and exists("/proc/stb/lcd/powerled"):
			mode = 4
			path = "/proc/stb/lcd/powerled"
		elif BOX_TYPE in ("dm7020hd", "dm7020hdv2") and exists("/proc/stb/fp/led_set"):
			mode = 5
			path = "/proc/stb/fp/led_set"
		elif MODEL in ("dags7362", "dags73625", "dags5") or BOX_TYPE in ("tmtwin4k", "revo4k", "force3uhd") and exists("/proc/stb/lcd/symbol_rec"):
			mode = 3
			path = "/proc/stb/lcd/symbol_rec"
		elif MODEL in ("sf8008", "sf8008m", "ustym4kpro", "ustym4ks2ottx", "beyonwizv2", "viper4k", "dagsmv200", "sfx6008", "sx88v2", "sx888") and exists("/proc/stb/fp/ledpowercolor"):
			mode = 6
			path = "/proc/stb/fp/ledpowercolor"
		elif exists("/proc/stb/lcd/symbol_recording") and exists("/proc/stb/lcd/symbol_record_1") and exists("/proc/stb/lcd/symbol_record_2"):
			mode = 7
			path = ""
		elif BoxInfo.getItem("DisplayDigitsOnly"):
			mode = 8
			path = "/proc/stb/power/vfd"
		else:
			mode = 0
			path = ""
		return mode, path

	def setTunerSymbol(self, symbol=None):
		if self.tunerSymbol != symbol:
			if self.tunerSymbol:
				fileWriteLine(join("/sys/class/leds", f"{self.tunerLedPrefix}::{self.tunerSymbol}", "brightness"), "0", source=MODULE_NAME)
			if symbol:
				fileWriteLine(join("/sys/class/leds", f"{self.tunerLedPrefix}::{symbol}", "brightness"), "1", source=MODULE_NAME)
			self.tunerSymbol = symbol

	def evUpdatedInfo(self):
		self.service = self.session.nav.getCurrentService()
		if BoxInfo.getItem("GTMediaCombo"):
			info = self.service and self.service.info()
			transponder = info and info.getInfoObject(iServiceInformation.sTransponderData)
			tunerType = transponder.get("tuner_type") if isinstance(transponder, dict) else None
			if BOX_TYPE == "gtcombo":
				symbol = None
				reference = self.session.nav.getCurrentlyPlayingServiceReference()
				if self.session.nav.isCurrentServiceIPTV():
					symbol = "iptv"
				elif reference and not reference.getPath() and tunerType == "DVB-S":
					symbol = "dvbs2"
				self.setTunerSymbol(symbol)
			else:
				self.setTunerSymbol({"ATSC": "atsc", "DVB-C": "cable", "DVB-T": "dvbt2", "ISDB-T": "isdb", "DVB-S": "dvbs2"}.get(tunerType))
		if MODEL == "u41":
			self.setAudio()
			self.setCrypted()
			self.setHBBTV()
			self.setPauseSymbol()
			self.setPlaySymbol()
			self.setPowerSymbol()
			self.setResolution()
			self.setTeletext()
			self.setTimer()
		self.setParentalControl()
		self.setSubtitle()
		del self.service

	def updateSymbols(self):
		def jobTask():
			self.setRecording()
			self.setPlaySymbol()
			if BOX_TYPE == "allwinnerh616":
				self.setPauseSymbol()
				self.setTimer()
			self.timer.startLongTimer(self.pollTime)

		threads.deferToThread(jobTask)

	def setAudio(self):
		path = self.ledConfig.get("symbol_dolby_audio")
		if path:
			audio = self.service.audioTracks()
			if audio:
				tracks = audio.getNumberOfTracks()
				value = "0"
				for index in range(tracks):
					info = audio.getTrackInfo(index)
					description = info.getDescription()
					if any(x in description for x in ("AC3", "AC-3", "DTS")):
						value = "1"
						break
				fileWriteLine(path, value, source=MODULE_NAME)

	def setCrypted(self):
		path = self.ledConfig.get("symbol_scrambled")
		if path:
			info = self.service and self.service.info()
			if info:
				fileWriteLine(path, "1" if info.getInfo(iServiceInformation.sIsCrypted) == 1 else "0", source=MODULE_NAME)

	def setHBBTV(self):
		path = self.ledConfig.get("symbol_epg")
		if path:
			info = self.service and self.service.info()
			if info:
				fileWriteLine(path, "1" if info.getInfoString(iServiceInformation.sHBBTVUrl) != "" else "0", source=MODULE_NAME)

	def setParentalControl(self):
		path = self.ledConfig.get("symbol_parent_rating")
		if path:
			service = self.session.nav.getCurrentlyPlayingServiceReference()
			fileWriteLine(path, "1" if service and parentalControl.getProtectionLevel(service.toCompareString()) != -1 else "0", source=MODULE_NAME)

	def setPauseSymbol(self):
		path = self.ledConfig.get("symbol_pause")
		if path:
			if BOX_TYPE == "allwinnerh616":  # Lit while a playback is paused.
				paused = BoxInfo.getItem("SeekStatePlay") and BoxInfo.getItem("StatePlayPause")
				fileWriteLine(path, "1" if paused else "0", source=MODULE_NAME)
			else:
				fileWriteLine(path, "0" if BoxInfo.getItem("StatePlayPause") else "1", source=MODULE_NAME)

	def setPlaySymbol(self):
		path = self.ledConfig.get("symbol_play")
		if path:
			playing = BoxInfo.getItem("SeekStatePlay")
			if BOX_TYPE == "allwinnerh616":  # Play or Pause, not both.
				playing = playing and not BoxInfo.getItem("StatePlayPause")
			fileWriteLine(path, "1" if playing else "0", source=MODULE_NAME)

	def setPowerSymbol(self):
		path = self.ledConfig.get("symbol_power", None)
		if path:
			fileWriteLine(path, "0" if BoxInfo.getItem("StandbyState") else "1", source=MODULE_NAME)

	def setRecording(self):
		if self.recMode:
			recordings = self.session.nav.getIndicatorRecordingsCount()
			match self.recMode:
				case 1:
					value = "3" if recordings else "0"
					fileWriteLine(self.recPath, value, source=MODULE_NAME)
				case 2:
					value = "1" if recordings else "0"
					fileWriteLine(self.recPath, value, source=MODULE_NAME)
				case 3:
					self.blink = not self.blink
					value = ""
					if recordings:
						if self.blink:
							value = "1"
							self.led = True
						else:
							value = "0"
							self.led = False
					elif self.led:
						value = "0"
					if value:
						fileWriteLine(self.recPath, value, source=MODULE_NAME)
				case 4:
					self.blink = not self.blink
					value = ""
					if recordings:
						if self.blink:
							value = "0"
							self.led = True
						else:
							value = "1"
							self.led = False
					elif self.led:
						value = "1"
					if value:
						fileWriteLine(self.recPath, value, source=MODULE_NAME)
				case 5:
					self.blink = not self.blink
					value = "0xffffffff"
					if recordings:
						if self.blink:
							value = "0x00000000"
							self.led = True
						else:
							self.led = False
					fileWriteLine(self.recPath, value, source=MODULE_NAME)
				case 6:
					self.blink = not self.blink
					if recordings:
						if self.blink:
							value = "0"
							self.led = True
						else:
							value = config.usage.lcd_ledstandbycolor.value if Screens.Standby.inStandby else config.usage.lcd_ledpowercolor.value
							self.led = False
					else:
						value = config.usage.lcd_ledstandbycolor.value if Screens.Standby.inStandby else config.usage.lcd_ledpowercolor.value
					fileWriteLine(self.recPath, value, source=MODULE_NAME)
				case 7:
					if recordings:
						fileWriteLine("/proc/stb/lcd/symbol_recording", "1", source=MODULE_NAME)
						fileWriteLine("/proc/stb/lcd/symbol_record_1", "1", source=MODULE_NAME)
						if recordings == 1:
							fileWriteLine("/proc/stb/lcd/symbol_record_2", "0", source=MODULE_NAME)
						elif recordings >= 2:
							fileWriteLine("/proc/stb/lcd/symbol_record_2", "1", source=MODULE_NAME)
					else:
						fileWriteLine("/proc/stb/lcd/symbol_recording", "0", source=MODULE_NAME)
						fileWriteLine("/proc/stb/lcd/symbol_record_1", "0", source=MODULE_NAME)
						fileWriteLine("/proc/stb/lcd/symbol_record_2", "0", source=MODULE_NAME)
				case 8:
					blinkMode = config.usage.blinking_display_clock_during_recording if Screens.Standby.inStandby else config.usage.blinking_rec_symbol_during_recording
					if not config.lcd.power.value:
						self.blink = False
					elif self.blink or (recordings and blinkMode.value == "DisplayBlink"):
						# Restore power after an off phase even if recording or blinking has stopped.
						if fileWriteLine(self.recPath, "1" if self.blink else "0", source=MODULE_NAME):
							self.blink = not self.blink

	def setResolution(self):
		path = self.ledConfig.get("symbol_hd")
		if path:
			info = self.service and self.service.info()
			if info:
				fileWriteLine(path, "1" if int(info.getInfo(iServiceInformation.sVideoWidth)) >= 1280 else "0", source=MODULE_NAME)

	def setSubtitle(self):
		subtitlePath = self.ledConfig.get("symbol_subtitle")
		smartcardPath = self.ledConfig.get("symbol_smartcard")
		if subtitlePath or smartcardPath:
			subtitle = self.service and self.service.subtitle()
			subtitleList = subtitle and subtitle.getSubtitleList()
			if subtitleList:
				subtitles = len(subtitleList)
				if subtitlePath:
					fileWriteLine(subtitlePath, "1" if subtitles else "0", source=MODULE_NAME)
				else:
					fileWriteLine(smartcardPath, "1" if subtitles else "0", source=MODULE_NAME)
			else:
				if subtitlePath:
					fileWriteLine(subtitlePath, "0", source=MODULE_NAME)
				else:
					fileWriteLine(smartcardPath, "0", source=MODULE_NAME)

	def setTeletext(self):
		path = self.ledConfig.get("symbol_teletext")
		if path:
			info = self.service and self.service.info()
			if info:
				fileWriteLine(path, "1" if int(info.getInfo(iServiceInformation.sTXTPID)) != -1 else "0", source=MODULE_NAME)

	def setTimer(self):
		path = self.ledConfig.get("symbol_timer")
		if path:
			fileWriteLine(path, "1" if self.session.nav.RecordTimer.getNextRecordingTime() > 0 else "0", source=MODULE_NAME)


def SymbolsCheck(session, **kwargs):
	global vfdSymbolsUpdater
	vfdSymbolsUpdater = VFDSymbolsUpdater(session)
