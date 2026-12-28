from os import listdir, remove, rename, replace, stat
from os.path import isfile, join
from re import search
from time import localtime, strftime, time
from weakref import ref as weakrefRef

from enigma import eActionMap, eDBoxLCD, eDVBDB, eEPGCache, ePoint, eRCInput, eServiceCenter, eServiceReference, eServiceReferenceDVB, eTimer, getPrevAsciiCode, iPlayableService, iServiceInformation, loadPNG

from RecordTimer import AFTEREVENT, RecordTimerEntry, TIMERTYPE
from ServiceReference import ServiceReference, getStreamRelayRef, hdmiInServiceRef, isRadioServiceReference, serviceRefAppendPath, service_types_radio_ref, service_types_tv_ref
from skin import EMERGENCY_SKIN, findSkinScreen, getSkinFactor
from Components.ActionMap import HelpableActionMap, HelpableNumberActionMap
from Components.ChoiceList import ChoiceEntryComponent, ChoiceList
from Components.config import ConfigSubsection, ConfigText, ConfigYesNo, config, configfile
from Components.Input import Input
from Components.MenuList import MenuList
from Components.NimManager import nimmanager
from Components.ParentalControl import TYPE_BOUQUET, TYPE_BOUQUETSERVICE, parentalControl
from Components.Pixmap import Pixmap
from Components.PluginComponent import plugins
from Components.ServiceEventTracker import InfoBarBase, ServiceEventTracker
from Components.ServiceList import ServiceList, ServiceListLegacy, refreshServiceList
from Components.SystemInfo import BoxInfo, getBoxDisplayName
from Components.UsageConfig import preferredTimerPath
from Components.Renderer.Picon import getChannelSelectionPiconName
from Components.Sources.Event import Event
from Components.Sources.List import List
from Components.Sources.RdsDecoder import RdsDecoder
from Components.Sources.ServiceEvent import ServiceEvent
from Components.Sources.StaticText import StaticText
from Plugins.Plugin import PluginDescriptor
try:
	from Plugins.SystemPlugins.PiPServiceRelation.plugin import getRelationDict
	plugin_PiPServiceRelation_installed = True
except ImportError:
	plugin_PiPServiceRelation_installed = False
from Screens.ButtonSetup import ButtonSetupActionMap, InfoBarButtonSetup, getButtonSetupFunctions
from Screens.ChoiceBox import ChoiceBox
from Screens.EpgSelection import EPGSelection
from Screens.EventView import showEventViewCallback
import Screens.InfoBar
from Screens.InputBox import PinInput
from Screens.MessageBox import MessageBox
from Screens.PictureInPicture import PictureInPicture
from Screens.RdsDisplay import RassInteractive
from Screens.Screen import Screen
from Screens.Setup import Setup
import Screens.Standby
from Screens.TimerEdit import TimerSanityConflict
from Screens.TimerEntry import InstantRecordTimerEntry, TimerEntry
from Screens.VirtualKeyBoard import VirtualKeyboard
from Tools.BoundFunction import boundFunction
from Tools.Directories import scopeConfig
from Tools.Notifications import RemovePopup
from Tools.NumericalTextInput import NumericalTextInput

MODE_TV = 0
MODE_RADIO = 1

HISTORY_SIZE = 20

FLAG_SERVICE_NEW_FOUND = 64
FLAG_IS_DEDICATED_3D = 128
FLAG_HIDE_VBI = 512
FLAG_CENTER_DVB_SUBS = 2048  # Defined in lib/dvb/idvb.h as dxNewFound = 64 and dxIsDedicated3D = 128.
FLAG_NO_AI_TRANSLATION = 8192
FLAG_DISABLE_BROADCAST_EIT = 131072

# Generic extension point for optional service-list info-key handlers.
# Plugins may register a handler for values added to config.usage.servicelist_infokey.
# Missing plugins simply mean no handler is present and the normal Event View remains the fallback.
SERVICELIST_INFOKEY_HANDLERS = {}


def registerServicelistInfoKeyHandler(key, callback):
	if key and callback:
		SERVICELIST_INFOKEY_HANDLERS[key] = callback
		return True
	return False


def unregisterServicelistInfoKeyHandler(key):
	try:
		del SERVICELIST_INFOKEY_HANDLERS[key]
	except KeyError:
		pass


def getServicelistInfoKeyHandler(key):
	return SERVICELIST_INFOKEY_HANDLERS.get(key)


# Values for csel.bouquet_mark_edit:
OFF = 0
EDIT_OFF = 0
EDIT_BOUQUET = 1
EDIT_ALTERNATIVES = 2
EDIT_FAVORITE = 3
EDIT_MOVE = 4
EDIT_PIP = 5

subservices_tv_ref = eServiceReference(eServiceReference.idDVB, eServiceReference.flagDirectory)
subservices_tv_ref.setPath("FROM BOUQUET \"groupedservices.virtualsubservices.tv\"")

service_types_tv = service_types_tv_ref.toString()
service_types_radio = service_types_radio_ref.toString()

multibouquet_tv_ref = eServiceReference(service_types_tv_ref)
multibouquet_tv_ref.setPath("FROM BOUQUET \"bouquets.tv\" ORDER BY bouquet")

singlebouquet_tv_ref = serviceRefAppendPath(service_types_tv_ref, " FROM BOUQUET \"userbouquet.favourites.tv\" ORDER BY bouquet")

multibouquet_radio_ref = eServiceReference(service_types_radio_ref)
multibouquet_radio_ref.setPath("FROM BOUQUET \"bouquets.radio\" ORDER BY bouquet")

singlebouquet_radio_ref = serviceRefAppendPath(service_types_radio_ref, " FROM BOUQUET \"userbouquet.favourites.radio\" ORDER BY bouquet")

# Configuration for last service:
config.tv = ConfigSubsection()
config.tv.lastservice = ConfigText()
config.tv.lastroot = ConfigText()
config.radio = ConfigSubsection()
config.radio.lastservice = ConfigText()
config.radio.lastroot = ConfigText()
config.servicelist = ConfigSubsection()
config.servicelist.lastmode = ConfigText(default="tv")
config.servicelist.startupservice = ConfigText()
config.servicelist.startupservice_standby = ConfigText()
config.servicelist.startupservice_onstandby = ConfigYesNo(default=False)
config.servicelist.startuproot = ConfigText()
config.servicelist.startupmode = ConfigText(default="tv")


def parseCurentEvent(items, isZapTimer=False):  # IanSav: This is only used once in here, why is it a global method?
	if items:
		item = items[0]
		begin = item[2] - (getattr(config.recording, "zap_margin_before" if isZapTimer else "margin_before").value * 60)
		end = item[2] + item[3] + (getattr(config.recording, "zap_margin_after" if isZapTimer else "margin_after").value * 60)
		name = item[1]
		description = item[5]
		eit = item[0]
		return begin, end, name, description, eit
	return False


def parseNextEvent(items, isZapTimer=False):  # IanSav: This is only used in once class in here, why is it a global method?
	if items and len(items) > 1:
		item = items[1]
		begin = item[2] - (getattr(config.recording, "zap_margin_before" if isZapTimer else "margin_before").value * 60)
		end = item[2] + item[3] + (getattr(config.recording, "zap_margin_after" if isZapTimer else "margin_after").value * 60)
		name = item[1]
		description = item[5]
		eit = item[0]
		return begin, end, name, description, eit
	return False
# IanSav: These two are almost identical and can be combined to reduce toe code size with almost no cost!
# JB: These 2 functions can probably go later and be a child function inside of doInstantTimer.


class ChannelSelectionBase(Screen):
	MODE_TV = 0
	MODE_RADIO = 1
	# Nested bouquets must not be named "userbouquet.*": eDVBDB treats every "userbouquet.*" file that is not listed
	# in bouquets.tv / bouquets.radio as unlinked and renames it to "*.del" (or adds it to the top level).
	SUB_BOUQUET_PREFIX = "subbouquet."
	USER_BOUQUET_PREFIX = "userbouquet."

	def __init__(self, session):
		def digitHelp():
			return _("LCN style QuickSelect entry selection") if config.usage.show_channel_jump_in_servicelist.value == "quick" else _("SMS style QuickSelect entry selection")

		def leftHelp():
			return _("Move to previous marker") if self.servicelist.isVertical() else _("Move to the previous item")

		def rightHelp():
			return _("Move to next marker") if self.servicelist.isVertical() else _("Move to the next item")

		Screen.__init__(self, session, enableHelp=True)
		self["key_red"] = StaticText(_("All Services"))
		self["key_green"] = StaticText(_("Reception Lists"))
		self["key_yellow"] = StaticText(_("Providers"))
		self["key_blue"] = StaticText(_("Bouquets"))
		self["list"] = self.createServiceList()
		self.servicelist = self["list"]
		self.numericalTextInput = NumericalTextInput(handleTimeout=False)
		self.servicePath = []
		self.servicePathTV = []
		self.servicePathRadio = []
		self.history = []
		self.rootChanged = False
		self.startRoot = None
		self.selectionNumber = ""
		self.clearNumberSelectionNumberTimer = eTimer()
		self.clearNumberSelectionNumberTimer.callback.append(self.clearNumberSelectionNumber)
		self.protectContextMenu = True
		self.dopipzap = False
		self.pathChangeDisabled = False
		self.movemode = False
		self.showSatDetails = False
		self["channelSelectBaseActions"] = HelpableNumberActionMap(self, ["ColorActions", "NumberActions", "InputAsciiActions"], {
			"red": (self.showAllServices, _("Show all available services")),
			"green": (boundFunction(self.showSatellites, changeMode=True), _("Show list of transponders")),
			"yellow": (self.showProviders, _("Show list of providers")),
			"blue": (self.showFavourites, _("Show list of bouquets")),
			"1": (self.keyNumberGlobal, digitHelp),
			"2": (self.keyNumberGlobal, digitHelp),
			"3": (self.keyNumberGlobal, digitHelp),
			"4": (self.keyNumberGlobal, digitHelp),
			"5": (self.keyNumberGlobal, digitHelp),
			"6": (self.keyNumberGlobal, digitHelp),
			"7": (self.keyNumberGlobal, digitHelp),
			"8": (self.keyNumberGlobal, digitHelp),
			"9": (self.keyNumberGlobal, digitHelp),
			"0": (self.keyNumberGlobal, digitHelp),
			"gotAsciiCode": self.keyAsciiCode
		}, prio=0, description=_("Channel Selection Actions"))
		self["navigationActions"] = HelpableActionMap(self, ["NavigationActions"], {
			"top": (self.servicelist.goTop, _("Move to the first line / screen")),
			"up": (self.servicelist.goLineUp, _("Move up a line")),
			"down": (self.servicelist.goLineDown, _("Move down a line")),
			"bottom": (self.servicelist.goBottom, _("Move to the last line / screen"))
		}, prio=0, description=_("Channel Selection Navigation Actions"))
		self["legacyNavigationActions"] = HelpableActionMap(self, ["NavigationActions", "PreviousNextActions"], {
			"pageUp": (self.nextBouquet, _("Move to next bouquet")),
			"previous": (self.prevMarker, _("Move to previous marker")),
			"left": (self.servicelist.goLeft, _("Move up a screen / Move to previous item")),
			"right": (self.servicelist.goRight, _("Move down a screen / Move to next item")),
			"next": (self.nextMarker, _("Move to next marker")),
			"pageDown": (self.prevBouquet, _("Move to previous bouquet"))
		}, prio=0, description=_("Channel Selection Navigation Actions"))
		self["legacyNavigationActions"].setEnabled(config.misc.actionLeftRightToPageUpPageDown.value)
		self["newNavigationActions"] = HelpableActionMap(self, ["NavigationActions"], {
			"pageUp": (self.servicelist.goPageUp, _("Move up a screen")),
			"first": (self.prevBouquet, _("Move to previous bouquet")),
			"left": (self.moveLeft, leftHelp),
			"right": (self.moveRight, rightHelp),
			"last": (self.nextBouquet, _("Move to next bouquet")),
			"pageDown": (self.servicelist.goPageDown, _("Move down a screen"))
		}, prio=0, description=_("Channel Selection Navigation Actions"))
		self["newNavigationActions"].setEnabled(not config.misc.actionLeftRightToPageUpPageDown.value)
		if "keymap.ntr" in config.usage.keymap.value:
			self["legacyNavigationActions"].setEnabled(False)
			self["newNavigationActions"].setEnabled(False)
			self["neutrinoNavigationActions"] = HelpableActionMap(self, ["NavigationActions", "PreviousNextActions"], {
				"pageUp": (self.servicelist.goPageUp, _("Move up a screen")),
				"previous": (self.prevMarker, _("Move to previous marker")),
				"right": (self.nextBouquet, _("Move to next bouquet")),
				"left": (self.prevBouquet, _("Move to previous bouquet")),
				"next": (self.nextMarker, _("Move to next marker")),
				"pageDown": (self.servicelist.goPageDown, _("Move down a screen"))
			}, prio=0, description=_("Channel Selection Navigation Actions"))

		self.mode = MODE_TV
		self.baseTitle = _("Channel Selection")
		self.function = EDIT_OFF
		self.getBouquetMode()
		self.instanceInfoBarSubserviceSelection = None
		self.onLayoutFinish.append(self.layoutFinished)
		self.onShown.append(self.applyKeyMap)

	def createServiceList(self):
		if config.channelSelection.screenStyle.value and config.channelSelection.widgetStyle.value:
			return ServiceList(self)
		return ServiceListLegacy(self)

	def layoutFinished(self):
		self.servicelist.instance.enableAutoNavigation(config.misc.actionLeftRightToPageUpPageDown.value and ("keymap.ntr" not in config.usage.keymap.value))  # Override list box navigation.

	def reloadSkin(self):
		selection = self.getCurrentSelection()
		Screen.reloadSkin(self)
		self.setCurrentSelection(selection)

	def applyKeyMap(self):  # IanSav: Should this be a NumericalTextInput mode?
		if config.usage.show_channel_jump_in_servicelist.value == "alpha":
			self.numericalTextInput.setUseableChars("abcdefghijklmnopqrstuvwxyz1234567890")
		else:
			self.numericalTextInput.setUseableChars("1234567890ABCDEFGHIJKLMNOPQRSTUVWXYZ")

	def keyNumberGlobal(self, number):
		if config.usage.show_channel_jump_in_servicelist.value == "quick":
			if self.isBasePathEqual(self.bouquet_root):
				if hasattr(self, "editMode") and self.editMode:
					if number == 2:
						self.renameEntry()
					if number == 6:
						self.toggleMoveMode(select=True)
					if number == 8:
						self.removeCurrentEntry(bouquet=False)
				else:
					self.numberSelectionActions(number)
			else:
				current_root = self.getRoot()
				if current_root and "FROM BOUQUET \"bouquets." in current_root.getPath():
					if hasattr(self, "editMode") and self.editMode:
						if number == 2:
							self.renameEntry()
						if number == 6:
							self.toggleMoveMode(select=True)
						if number == 8:
							self.removeCurrentEntry(bouquet=True)
					else:
						self.numberSelectionActions(number)
				else:
					charstr = self.numericalTextInput.getKey(number)
					if len(charstr) == 1:
						self.servicelist.moveToChar(charstr[0])
		else:
			charstr = self.numericalTextInput.getKey(number)
			if len(charstr) == 1:
				self.servicelist.moveToChar(charstr[0])

	def moveTop(self):  # This is used by InfoBarGenerics.
		self.servicelist.goTop()

	def moveUp(self):  # This is used by InfoBarGenerics.
		if self.servicelist.isVertical():
			self.servicelist.goLineUp()
		else:
			self.servicelist.goLeft()

	def moveLeft(self):
		if self.servicelist.isVertical():
			self.prevMarker()
		else:
			self.servicelist.goLeft()

	def moveRight(self):
		if self.servicelist.isVertical():
			self.nextMarker()
		else:
			self.servicelist.goRight()

	def moveDown(self):  # This is used by InfoBarGenerics.
		if self.servicelist.isVertical():
			self.servicelist.goLineDown()
		else:
			self.servicelist.goRight()

	def moveEnd(self):  # This is used by InfoBarGenerics.
		self.servicelist.goBottom()

	def getCurrentMode(self):
		return self.mode

	def setCurrentMode(self, mode):
		if mode != MODE_RADIO:
			mode = MODE_TV
		self.servicePath = self.servicePathRadio if mode == MODE_RADIO else self.servicePathTV
		self.mode = mode
		self.getBouquetMode()
		self.buildTitle()
		# modeString = {MODE_RADIO: "Radio", MODE_TV: "TV"}.get(mode)
		# print(f"[ChannelSelection] DEBUG {modeString} Mode selected.")

	def setTvMode(self):
		self.setCurrentMode(MODE_TV)

	def setRadioMode(self):
		self.setCurrentMode(MODE_RADIO)

	def getBouquetMode(self):
		if self.mode == MODE_TV:
			self.service_types_ref = service_types_tv_ref
			self.bouquet_root = eServiceReference(multibouquet_tv_ref if config.usage.multibouquet.value else singlebouquet_tv_ref)
		else:
			self.service_types_ref = service_types_radio_ref
			self.bouquet_root = eServiceReference(multibouquet_radio_ref if config.usage.multibouquet.value else singlebouquet_radio_ref)
		self.service_types = self.service_types_ref.toString()
		self.bouquet_rootstr = self.bouquet_root.toString()

	def buildTitle(self):
		mode = _("TV") if self.mode == MODE_TV else _("Radio")
		title = self.baseTitle
		length = len(self.servicePath)
		if length > 0:
			title = self.getServiceName(self.servicePath[0])
			if length > 1:
				reference = self.servicePath[length - 1]
				if reference:
					title = self.getServiceName(reference)
		functionType = {
			EDIT_ALTERNATIVES: _("Alternative Edit"),
			EDIT_BOUQUET: _("Bouquet Edit"),
			EDIT_FAVORITE: _("Favorite Edit"),
			EDIT_MOVE: _("Move Mode"),
			EDIT_PIP: _("PiP")
		}.get(self.function)
		functionType = f" [{functionType}]" if functionType else ""
		self.setTitle(f"{mode} - {title}{functionType}")
		# self.setTitle("{title} ({mode}){functionType}")
		# print(f"[ChannelSelection] buildTitle DEBUG: Setting title='{self.getTitle()}'.")

	def getServiceName(self, serviceReference):
		serviceNameTmp = ServiceReference(serviceReference).getServiceName()
		serviceName = serviceNameTmp.replace(_("(TV)") if self.mode == MODE_TV else _("(Radio)"), "").replace("  ", " ").strip()
		# print(f"[ChannelSelection] getServiceName DEBUG: Service Name Before='{serviceNameTmp}', After='{serviceName}'.")
		if "User - bouquets" in serviceName:
			return _("User - Bouquets")
		if not serviceName:
			servicePath = serviceReference.getPath()
			if "FROM PROVIDERS" in servicePath:
				return _("Providers")
			if "FROM SATELLITES" in servicePath:
				return _("Reception Lists")
			if "ORDER BY name" in servicePath:
				return _("All Services")
			if self.isSubservices(serviceReference):
				return _("Subservices")
		elif serviceName == "favourites" and not config.usage.multibouquet.value:  # Translate single bouquet favourites
			return _("Bouquets")
		return serviceName

	def setRoot(self, root, justSet=False):
		if self.startRoot is None:
			self.startRoot = self.getRoot()
		path = root.getPath()
		isBouquet = "FROM BOUQUET" in path and (root.flags & eServiceReference.isDirectory)
		inBouquetRootList = "FROM BOUQUET \"bouquets." in path  # FIXME: Hack.
		if not inBouquetRootList and isBouquet:
			self.servicelist.setMode(ServiceList.MODE_FAVOURITES)
		elif path == serviceRefAppendPath(self.service_types_ref, "ORDER BY name").getPath():
			self.servicelist.setMode(ServiceList.MODE_ALL)
		else:
			self.servicelist.setMode(ServiceList.MODE_NORMAL)
		self.servicelist.setRoot(root, justSet)
		self.rootChanged = True
		self.buildTitle()

	def clearPath(self):
		del self.servicePath[:]

	def enterPath(self, ref, justSet=False):
		self.servicePath.append(ref)
		self.setRoot(ref, justSet)

	def getBouquetNumOffset(self, bouquet):
		if bouquet is None or not config.usage.multibouquet.value:  # The root is None while the channel list is being rebuilt.
			return 0
		offset = 0
		if "userbouquet." in bouquet.toCompareString():
			serviceHandler = eServiceCenter.getInstance()
			servicelist = serviceHandler.list(bouquet)
			if servicelist is not None:
				while True:
					serviceIterator = servicelist.getNext()
					if not serviceIterator.valid():  # Check if end of list.
						break
					number = serviceIterator.getChannelNum()
					if number > 0:
						offset = number - 1
						break
		return offset

	def enterUserbouquet(self, root, save_root=True):
		self.clearPath()
		self.getBouquetMode()
		if self.bouquet_root:
			self.enterPath(self.bouquet_root)
		self.enterPath(root)
		if self.isSubservices(root):
			self.enterSubservices()
		self.startRoot = None
		if save_root:
			self.saveRoot()

	def pathUp(self, justSet=False):
		prev = self.servicePath.pop()
		if self.servicePath:
			current = self.servicePath[-1]
			self.setRoot(current, justSet)
			if not justSet:
				self.setCurrentSelection(prev)
		return prev

	def isBasePathEqual(self, ref):
		if len(self.servicePath) > 1 and self.servicePath[0] == ref:
			return True
		return False

	def isPrevPathEqual(self, ref):
		length = len(self.servicePath)
		if length > 1 and self.servicePath[length - 2] == ref:
			return True
		return False

	def preEnterPath(self, refstr):
		return False

	def showAllServices(self):
		self["key_green"].setText(_("Reception Lists"))
		if not self.pathChangeDisabled:
			ref = serviceRefAppendPath(self.service_types_ref, "ORDER BY name")
			if not self.preEnterPath(ref.toString()):
				currentRoot = self.getRoot()
				if currentRoot is None or currentRoot != ref:
					self.clearPath()
					self.enterPath(ref)
					playingref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
					if playingref:
						self.setCurrentSelectionAlternative(playingref)

	def showSatellites(self, changeMode=False):
		if not self.pathChangeDisabled:
			ref = serviceRefAppendPath(self.service_types_ref, "FROM SATELLITES ORDER BY satellitePosition")
			self["key_green"].setText(_("Simple") if self.showSatDetails else _("Extended"))
			if not self.preEnterPath(ref.toString()):
				justSet = False
				prev = None
				if self.isBasePathEqual(ref):
					if self.isPrevPathEqual(ref):
						justSet = True
					prev = self.pathUp(justSet)
				else:
					currentRoot = self.getRoot()
					if currentRoot is None or currentRoot != ref:
						justSet = True
						self.clearPath()
						self.enterPath(ref, True)
					if changeMode and currentRoot and currentRoot == ref:
						self.showSatDetails = not self.showSatDetails
						justSet = True
						self.clearPath()
						self.enterPath(ref, True)
						self["key_green"].setText(_("Simple") if self.showSatDetails else _("Extended"))
				if justSet:
					addCableAndTerrestrialLater = []
					serviceHandler = eServiceCenter.getInstance()
					servicelist = serviceHandler.list(ref)
					if servicelist is not None:
						while True:
							service = servicelist.getNext()
							if not service.valid():  # Check if end of list.
								break
							unsigned_orbpos = service.getUnsignedData(4) >> 16
							orbpos = service.getData(4) >> 16
							if orbpos < 0:
								orbpos += 3600
							if "FROM PROVIDER" in service.getPath():
								service_type = self.showSatDetails and _("Providers")
							elif (f"flags == {FLAG_SERVICE_NEW_FOUND}") in service.getPath():
								service_type = self.showSatDetails and _("New")
							else:
								service_type = _("Services")
							if service_type:
								if unsigned_orbpos == 0xFFFF:  # Cable.
									service_name = _("Cable")
									addCableAndTerrestrialLater.append((f"{service_name} - {service_type}", service.toString()))
								elif unsigned_orbpos == 0xEEEE:  # Terrestrial.
									service_name = _("Terrestrial")
									addCableAndTerrestrialLater.append((f"{service_name} - {service_type}", service.toString()))
								else:
									try:
										service_name = str(nimmanager.getSatDescription(orbpos))
									except Exception:
										if orbpos > 1800:  # West.
											orbpos = 3600 - orbpos
											h = _("W")
										else:
											h = _("E")
										service_name = f"{orbpos // 10}.{orbpos % 10}{h}"
									service.setName(f"{service_name} - {service_type}")
									self.servicelist.addService(service)
						cur_ref = self.session.nav.getCurrentlyPlayingServiceReference()
						self.servicelist.sort()
						if cur_ref:
							# pos = self.service_types.rfind(":")  # DEBUG NOTE: This doesn't appear to be used.
							ref = eServiceReference(self.service_types_ref)
							path = f"(channelID == {cur_ref.getUnsignedData(4):08x}{cur_ref.getUnsignedData(2):04x}{cur_ref.getUnsignedData(3):04x}) && {self.service_types_ref.getPath()} ORDER BY name"
							ref.setPath(path)
							ref.setName(_("Current transponder"))
							self.servicelist.addService(ref, beforeCurrent=True)
							if self.getSubservices():  # Add subservices selection if available.
								ref = eServiceReference(subservices_tv_ref)
								ref.setName(self.getServiceName(ref))
								self.servicelist.addService(ref, beforeCurrent=True)
						for (service_name, service_ref) in addCableAndTerrestrialLater:
							ref = eServiceReference(service_ref)
							ref.setName(service_name)
							self.servicelist.addService(ref, beforeCurrent=True)
						self.servicelist.fillFinished()
						if prev is not None:
							self.setCurrentSelection(prev)
						elif cur_ref:
							op = cur_ref.getUnsignedData(4)
							if op >= 0xffff:
								hop = op >> 16
								if op >= 0x10000000 and (op & 0xffff):
									op &= 0xffff0000
								path = f"(satellitePosition == {hop}) && {self.service_types_ref.getPath()} ORDER BY name"
								ref = eServiceReference(eServiceReference.idDVB, eServiceReference.flagDirectory, path)
								ref.setUnsignedData(4, op)
								self.setCurrentSelectionAlternative(ref)

	def showProviders(self):
		self["key_green"].setText(_("Reception Lists"))
		if not self.pathChangeDisabled:
			ref = serviceRefAppendPath(self.service_types_ref, " FROM PROVIDERS ORDER BY name")
			if not self.preEnterPath(ref.toString()):
				if self.isBasePathEqual(ref):
					self.pathUp()
				else:
					currentRoot = self.getRoot()
					if currentRoot is None or currentRoot != ref:
						self.clearPath()
						self.enterPath(ref)
						service = self.session.nav.getCurrentService()
						if service:
							info = service.info()
							if info:
								provider = info.getInfoString(iServiceInformation.sProvider)
								ref = eServiceReference(eServiceReference.idDVB, eServiceReference.flagDirectory)
								ref.setPath(f"(provider == \"{provider}\") && {self.service_types_ref.getPath()} ORDER BY name")
								ref.setName(provider)
								self.setCurrentSelectionAlternative(ref)

	def changeBouquet(self, direction):
		if not self.pathChangeDisabled:
			if len(self.servicePath) > 1:
				ref = serviceRefAppendPath(self.service_types_ref, " FROM SATELLITES ORDER BY satellitePosition")
				if self.isBasePathEqual(ref):
					self.showSatellites()
					start = self.getCurrentSelection()
				else:
					start = self.pathUp()
				ref = None
				if not (start and start.flags & eServiceReference.isInvisible):  # An invisible bouquet is not in the list, so it is not selected now.
					if direction < 0:
						self.servicelist.goLineUp()
					else:
						self.servicelist.goLineDown()
					ref = self.getCurrentSelection()
				if start and not (ref and ref.flags & eServiceReference.isDirectory and not ref.flags & eServiceReference.isGroup):
					# Inside a bouquet the neighbours of a sub-bouquet are mostly services, so go to the next sub-bouquet.
					ref = self.getNextSubBouquet(start, direction)
					self.setCurrentSelection(ref)
				if ref and ref.flags & (eServiceReference.isDirectory | eServiceReference.isGroup):  # Never enter a service.
					self.enterPath(ref)
				prev = None
				root = self.getRoot()
				for path in self.history:
					if len(path) > 2 and path[1] == root:
						prev = path[2]
				if prev is not None:
					self.setCurrentSelection(prev)

	def getNextSubBouquet(self, ref, direction):
		# Search the content instead of moving the selection line by line, each move updates the whole screen.
		# The list does not show invisible bouquets, so only ref itself can be one of them.
		serviceList = eServiceCenter.getInstance().list(self.getRoot())
		subBouquets = [x for x in (serviceList and serviceList.getContent("R")) or [] if x.flags & eServiceReference.isDirectory and not x.flags & eServiceReference.isGroup and (x == ref or not x.flags & eServiceReference.isInvisible)]
		if ref in subBouquets:
			return subBouquets[(subBouquets.index(ref) + (-1 if direction < 0 else 1)) % len(subBouquets)]
		return ref

	def inBouquet(self):
		if self.servicePath and self.servicePath[0] == self.bouquet_root:
			return True
		return False

	def atBegin(self):
		return self.servicelist.atBegin()

	def atEnd(self):
		return self.servicelist.atEnd()

	def nextBouquet(self):
		if "reverseB" in config.usage.servicelist_cursor_behavior.value:
			if config.usage.channelbutton_mode.value == "0" or config.usage.channelbutton_mode.value == "3":
				self.changeBouquet(-1)
			else:
				self.servicelist.goLineDown()
		else:
			if config.usage.channelbutton_mode.value == "0" or config.usage.channelbutton_mode.value == "3":
				self.changeBouquet(+1)
			else:
				self.servicelist.goLineUp()

	def prevBouquet(self):
		if "reverseB" in config.usage.servicelist_cursor_behavior.value:
			if config.usage.channelbutton_mode.value == "0" or config.usage.channelbutton_mode.value == "3":
				self.changeBouquet(+1)
			else:
				self.servicelist.goLineUp()
		else:
			if config.usage.channelbutton_mode.value == "0" or config.usage.channelbutton_mode.value == "3":
				self.changeBouquet(-1)
			else:
				self.servicelist.goLineDown()

	def showFavourites(self):
		self["key_green"].setText(_("Reception Lists"))
		if not self.pathChangeDisabled:
			if not self.preEnterPath(self.bouquet_root.toString()):
				if self.isBasePathEqual(self.bouquet_root):
					self.pathUp()
				else:
					currentRoot = self.getRoot()
					if currentRoot is None or currentRoot != self.bouquet_root:
						self.clearPath()
						self.enterPath(self.bouquet_root)
						if not config.usage.multibouquet.value:
							playingref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
							if playingref:
								self.setCurrentSelectionAlternative(playingref)

	def numberSelectionActions(self, number):
		if not (hasattr(self, "movemode") and self.movemode):
			if len(self.selectionNumber) > 4:
				self.clearNumberSelectionNumber()
			self.selectionNumber = self.selectionNumber + str(number)
			ref, bouquet = Screens.InfoBar.InfoBar.instance.searchNumber(int(self.selectionNumber), bouquet=self.getRoot())
			if ref:
				if not ref.flags & eServiceReference.isMarker:
					self.enterUserbouquet(bouquet, save_root=False)
					self.servicelist.setCurrent(ref)
				self.clearNumberSelectionNumberTimer.start(1000, True)
			else:
				self.clearNumberSelectionNumber()

	def clearNumberSelectionNumber(self):
		self.clearNumberSelectionNumberTimer.stop()
		self.selectionNumber = ""

	def keyAsciiCode(self):
		charstr = chr(getPrevAsciiCode())
		if len(charstr) == 1:
			self.servicelist.moveToChar(charstr[0])

	def getRoot(self):
		return self.servicelist.getRoot()

	def getCurrentSelection(self):
		return self.servicelist.getCurrent()

	def setCurrentSelection(self, service):
		if service:
			self.servicelist.setCurrent(service, adjust=False)

	def setCurrentSelectionAlternative(self, ref):
		if self.bouquet_mark_edit == EDIT_ALTERNATIVES and not (ref.flags & eServiceReference.isDirectory):
			for markedService in self.servicelist.getMarked():
				markedService = eServiceReference(markedService)
				self.setCurrentSelection(markedService)
				if markedService == self.getCurrentSelection():
					return
		self.setCurrentSelection(ref)

	def getBouquetFilename(self, ref):
		match = search(r"FROM BOUQUET \"([^\"]+)\"", ref.getPath()) if ref else None
		return match.group(1) if match else None

	def isUserBouquetRef(self, ref):
		filename = self.getBouquetFilename(ref)
		return bool(filename and filename.startswith((self.USER_BOUQUET_PREFIX, self.SUB_BOUQUET_PREFIX)))

	def getBouquetList(self, recursive=False, includeRoot=False):
		# The default (top level only) is used by the EPG and the info bar, recursive=True adds the
		# sub-bouquets as "Parent > Child" entries for the bouquet selectors of the context menu.
		bouquets = []
		if self.isSubservices():
			bouquets.append((self.getServiceName(subservices_tv_ref), subservices_tv_ref))
		serviceHandler = eServiceCenter.getInstance()
		if config.usage.multibouquet.value:
			if includeRoot:
				info = serviceHandler.info(self.bouquet_root)
				if info:
					bouquets.append((info.getName(self.bouquet_root).strip() or _("Bouquets"), self.bouquet_root))  # bouquets.tv often has an empty #NAME.
			list = serviceHandler.list(self.bouquet_root)
			if list:
				visited = set()
				while True:
					s = list.getNext()
					if not s.valid():
						break
					if s.flags & eServiceReference.isDirectory and not s.flags & eServiceReference.isInvisible:
						info = serviceHandler.info(s)
						if info:
							bouquets.append((info.getName(s), s))
							if recursive:
								visited.add(self.getBouquetFilename(s))
								bouquets.extend(self.getSubBouquetList(s, info.getName(s), visited))
				return bouquets
		else:
			info = serviceHandler.info(self.bouquet_root)
			if info:
				bouquets.append((info.getName(self.bouquet_root), self.bouquet_root))
			return bouquets
		return None

	def getSubBouquetList(self, bouquet, prefix, visited):
		bouquets = []
		serviceHandler = eServiceCenter.getInstance()
		serviceList = serviceHandler.list(bouquet)
		for ref in (serviceList and serviceList.getContent("R")) or []:
			if ref.flags & eServiceReference.isDirectory and not ref.flags & (eServiceReference.isInvisible | eServiceReference.isGroup) and self.isUserBouquetRef(ref):
				filename = self.getBouquetFilename(ref)
				info = serviceHandler.info(ref)
				if info and filename not in visited:  # The visited check also protects against bouquets that contain each other.
					visited.add(filename)
					name = f"{prefix} > {info.getName(ref)}"
					bouquets.append((name, ref))
					bouquets.extend(self.getSubBouquetList(ref, name, visited))
		return bouquets

	def keyGoUp(self):
		if len(self.servicePath) > 1:
			if self.isBasePathEqual(self.bouquet_root):
				self.showFavourites()
			else:
				ref = serviceRefAppendPath(self.service_types_ref, " FROM SATELLITES ORDER BY satellitePosition")
				if self.isBasePathEqual(ref):
					self.showSatellites()
				else:
					ref = serviceRefAppendPath(self.service_types_ref, " FROM PROVIDERS ORDER BY name")
					if self.isBasePathEqual(ref):
						self.showProviders()
					else:
						self.showAllServices()

	def nextMarker(self):
		self.servicelist.moveToNextMarker()

	def prevMarker(self):
		self.servicelist.moveToPrevMarker()

	def gotoCurrentServiceOrProvider(self, ref):
		if _("Providers") in ref.getName():
			service = self.session.nav.getCurrentService()
			if service:
				info = service.info()
				if info:
					provider = info.getInfoString(iServiceInformation.sProvider)
					op = self.session.nav.getCurrentlyPlayingServiceOrGroup().getUnsignedData(4) >> 16
					ref = eServiceReference(eServiceReference.idDVB, eServiceReference.flagDirectory)
					ref.setPath(f"(provider == \"{provider}\") && (satellitePosition == {op}) && {self.service_types_ref.getPath()} ORDER BY name")
					ref.setName(provider)
					self.servicelist.setCurrent(eServiceReference(ref))
		elif not self.isBasePathEqual(self.bouquet_root) or self.bouquet_mark_edit == EDIT_ALTERNATIVES or (self.startRoot and self.startRoot != ref):
			playingref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
			if playingref:
				self.setCurrentSelectionAlternative(playingref)

	def enterSubservices(self, service=None, subservices=[]):
		subservices = subservices or self.getSubservices(service)
		if subservices:
			self.clearPath()
			self.enterPath(subservices_tv_ref)
			self.fillVirtualSubservices(service, subservices)

	def getSubservices(self, service=None):
		if not service:
			service = self.session.nav.getCurrentlyPlayingServiceReference()
		if self.instanceInfoBarSubserviceSelection is None:
			from Screens.InfoBarGenerics import instanceInfoBarSubserviceSelection  # This must be here as the class won't be initialized at module load time.
			self.instanceInfoBarSubserviceSelection = instanceInfoBarSubserviceSelection
		if self.instanceInfoBarSubserviceSelection:
			subserviceGroups = self.instanceInfoBarSubserviceSelection.getSubserviceGroups()
			if subserviceGroups and service:
				refstr = service.toCompareString()
				if "%3a" in refstr:
					refstr = service.toString()
				ref_in_subservices_group = [x for x in subserviceGroups if refstr in x]
				if ref_in_subservices_group:
					return ref_in_subservices_group[0]
		return []

	def fillVirtualSubservices(self, service=None, subservices=[]):
		self.servicelist.setMode(ServiceList.MODE_NORMAL)  # No numbers
		for subservice in subservices or self.getSubservices(service):
			self.servicelist.addService(eServiceReference(subservice))
		# self.servicelist.sort()
		self.setCurrentSelection(service or self.session.nav.getCurrentlyPlayingServiceReference())

	def isSubservices(self, path=None):
		return subservices_tv_ref == (path or self.getRoot() or eServiceReference())

	def getMutableList(self, root=eServiceReference()):  # Override for subservices
		# ChannelContextMenu.inBouquet = True --> Wrong menu
		if self.isSubservices():
			return None
		return ChannelSelectionEdit.getMutableList(self, root)


class ChannelSelectionEdit:
	FIXED_USER_BOUQUETS = ("favourites", "LastScanned")  # Managed by enigma2 itself, they must stay on the top level.
	BOUQUET_SEARCH_DIRS = ("alternatives", "bouquets", "")  # Same search order as eDVBDB::loadBouquet().

	def __init__(self):
		class ChannelSelectionEditActionMap(HelpableActionMap):
			def __init__(self, csel, contexts=None, actions=None, prio=0, description=None):
				contexts = contexts or []
				actions = actions or {}
				HelpableActionMap.__init__(self, csel, contexts, actions, prio, description)
				self.csel = csel

			def action(self, contexts, action):
				if action == "cancel":
					self.csel.handleEditCancel()
					return 0  # Fall-through.
				elif action == "ok":
					return 0  # Fall-through.
				else:
					return HelpableActionMap.action(self, contexts, action)

		self.entry_marked = False
		self.bouquet_mark_edit = EDIT_OFF
		self.mutableList = None
		self.mutableListRoot = None  # The bouquet of self.mutableList.
		self.__marked = []
		self.saved_root = None
		self.current_ref = None
		self.editMode = False
		self.confirmRemove = True
		self["key_menu"] = StaticText(_("MENU"))
		self["channelSelectEditActions"] = ChannelSelectionEditActionMap(self, ["ChannelSelectEditActions", "OkCancelActions"], {
			"contextMenu": (self.doContext, _("Open the context menu"))
		}, prio=0, description=_("Channel Selection Actions"))

	def getMutableList(self, root=eServiceReference()):
		if self.mutableList is not None:
			return self.mutableList
		serviceHandler = eServiceCenter.getInstance()
		if not root.valid():
			root = self.getRoot()
		list = root and serviceHandler.list(root)
		if list is not None:
			return list.startEdit()
		return None

	def buildBouquetID(self, str):
		tmp = str.lower()
		name = ""
		for c in tmp:
			if ("a" <= c <= "z") or ("0" <= c <= "9"):
				name += c
			else:
				name += "_"
		return name

	def renameEntry(self):
		self.editMode = True
		cur = self.getCurrentSelection()
		if cur and cur.valid():
			name = eServiceCenter.getInstance().info(cur).getName(cur) or ServiceReference(cur).getServiceName() or ""
			name = name.replace("\xc2\x86", "").replace("\xc2\x87", "")
			if name:
				self.session.openWithCallback(self.renameEntryCallback, VirtualKeyboard, title=_("Please enter new name:"), text=name)
		else:
			return 0

	def renameEntryCallback(self, name):
		if name:
			mutableList = self.getMutableList()
			if mutableList:
				current = self.servicelist.getCurrent()
				current.setName(name)
				index = self.servicelist.getCurrentIndex()
				mutableList.removeService(current, False)
				mutableList.addService(current)
				mutableList.moveService(current, index)
				self.saveBouquet(mutableList, self.getRoot())
				self.servicelist.addService(current, True)
				self.servicelist.removeCurrent()
				if not self.servicelist.atEnd():
					self.servicelist.goLineUp()

	def addHDMIIn(self, name):
		current = self.servicelist.getCurrent()
		mutableList = self.getMutableList()
		ref = hdmiInServiceRef()
		ref.setName(name)
		if mutableList and current and current.valid():
			if not mutableList.addService(ref, current):
				parentalControl.bouquetsEdited(self.getRoot())
				self.servicelist.addService(ref, True)
				self.saveBouquet(mutableList, self.getRoot())

	def addMarker(self, name):
		current = self.servicelist.getCurrent()
		mutableList = self.getMutableList()
		cnt = 0
		while mutableList:
			ref = eServiceReference(eServiceReference.idDVB, eServiceReference.isMarker, cnt)
			ref.setName(name)
			if current and current.valid():
				if not mutableList.addService(ref, current):
					self.servicelist.addService(ref, True)
					self.saveBouquet(mutableList, self.getRoot())
					break
			elif not mutableList.addService(ref):
				self.servicelist.addService(ref, True)
				self.saveBouquet(mutableList, self.getRoot())
				break
			cnt += 1

	def addAlternativeServices(self):
		cur_service = ServiceReference(self.getCurrentSelection())
		root = self.getRoot()
		cur_root = root and ServiceReference(root)
		mutableBouquet = cur_root.list().startEdit()
		if mutableBouquet:
			name = cur_service.getServiceName()
			flags = eServiceReference.isGroup | eServiceReference.canDescent | eServiceReference.mustDescent
			if self.mode == MODE_TV:
				ref = eServiceReference(eServiceReference.idDVB, flags, eServiceReferenceDVB.dTv)
				ref.setPath(f"FROM BOUQUET \"alternatives.{self.buildBouquetID(name)}.tv\" ORDER BY bouquet")
			else:
				ref = eServiceReference(eServiceReference.idDVB, flags, eServiceReferenceDVB.dRadio)
				ref.setPath(f"FROM BOUQUET \"alternatives.{self.buildBouquetID(name)}.radio\" ORDER BY bouquet")
			new_ref = ServiceReference(ref)
			if not mutableBouquet.addService(new_ref.ref, cur_service.ref):
				mutableBouquet.removeService(cur_service.ref)
				if not self.saveBouquet(mutableBouquet, root):
					eDVBDB.getInstance().reloadBouquets()  # Drop the change that was not saved.
					return
				eDVBDB.getInstance().reloadBouquets()
				mutableAlternatives = new_ref.list().startEdit()
				if mutableAlternatives:
					mutableAlternatives.setListName(name)
					if mutableAlternatives.addService(cur_service.ref):
						print(f"[ChannelSelection] Add '{cur_service.ref.toString()}' to new alternatives failed!")
					self.saveBouquet(mutableAlternatives, new_ref.ref)
					self.servicelist.addService(new_ref.ref, True)
					self.servicelist.removeCurrent()
					parentalControl.bouquetsEdited(root)
					if not self.atEnd():
						self.servicelist.goLineUp()
					if cur_service.ref.toString() == self.lastservice.value:
						self.saveChannel(new_ref.ref)
					if self.startServiceRef and cur_service.ref == self.startServiceRef:
						self.startServiceRef = new_ref.ref
				else:
					print("[ChannelSelection] Get mutable list for new created alternatives failed!")
			else:
				print(f"[ChannelSelection] Add '{str}' to '{cur_root.getServiceName()}' failed!")
		else:
			print("[ChannelSelection] The bouquet list is not editable.")

	def addBouquet(self, bName, services):
		serviceHandler = eServiceCenter.getInstance()
		mutableBouquetList = serviceHandler.list(self.bouquet_root).startEdit()
		if mutableBouquetList:
			if self.mode == MODE_TV:
				bName = f"{bName} {_('(TV)')}"
				new_bouquet_ref = eServiceReference(service_types_tv_ref)
				new_bouquet_ref.setPath(f"FROM BOUQUET \"userbouquet.{self.buildBouquetID(bName)}.tv\" ORDER BY bouquet")
			else:
				bName = f"{bName} {_('(Radio)')}"
				new_bouquet_ref = eServiceReference(service_types_radio_ref)
				new_bouquet_ref.setPath(f"FROM BOUQUET \"userbouquet.{self.buildBouquetID(bName)}.radio\" ORDER BY bouquet")
			if not mutableBouquetList.addService(new_bouquet_ref):
				if not self.saveBouquet(mutableBouquetList, self.bouquet_root):
					eDVBDB.getInstance().reloadBouquets()  # Drop the change that was not saved.
					return
				eDVBDB.getInstance().reloadBouquets()
				mutableBouquet = serviceHandler.list(new_bouquet_ref).startEdit()
				if mutableBouquet:
					mutableBouquet.setListName(bName)
					if services is not None:
						for service in services:
							if mutableBouquet.addService(service):
								print(f"[ChannelSelection] Add '{service.toString()}' to new bouquet failed!")
					self.saveBouquet(mutableBouquet, new_bouquet_ref)
				else:
					print("[ChannelSelection] Get mutable list for new created bouquet failed!")
				# Do some voodoo to check if current_root is equal to bouquet_root.
				cur_root = self.getRoot()
				str1 = cur_root and cur_root.getPath()
				pos1 = str1.find("FROM BOUQUET") if str1 else -1
				pos2 = self.bouquet_root.getPath().find("FROM BOUQUET")
				if pos1 != -1 and pos2 != -1 and str1[pos1:] == self.bouquet_root.getPath()[pos2:]:
					self.servicelist.addService(new_bouquet_ref)
					self.servicelist.resetRoot()
			else:
				print(f"[ChannelSelection] Add '{new_bouquet_ref.toString()}' to bouquets failed!")
		else:
			print("[ChannelSelection] The bouquet list is not editable.")

	def flushBouquet(self, mutableList, bouquet):
		# eDVBDB::loadBouquet() reads a bouquet from "alternatives" or "bouquets" first, but eBouquet::flushChanges()
		# always writes it to /etc/enigma2. Move the saved file over the one that is loaded, or the next reload of the
		# bouquets would read the old file again and the change would be lost.
		if mutableList is self.mutableList:  # In move mode the user can show another bouquet before the list is saved.
			bouquet = self.mutableListRoot
		started = int(time()) - 2  # Some file systems store the modification time in whole or even two seconds.
		if mutableList.flushChanges():
			return False
		filename = self.getBouquetFilename(bouquet)
		if filename:
			saved = join(scopeConfig, filename)
			for directory in self.BOUQUET_SEARCH_DIRS[:-1]:
				path = join(scopeConfig, directory, filename)
				if isfile(path):
					try:
						if stat(saved).st_mtime >= started:  # Only a file that was written just now.
							replace(saved, path)
						else:
							print(f"[ChannelSelection] Error: The saved bouquet '{saved}' was not found!")
							return False
					except OSError as err:
						print(f"[ChannelSelection] Error: Move '{saved}' to '{path}' failed! ({err})")
						return False
					break
		return True

	def saveBouquet(self, mutableList, bouquet=None):
		# A change that is not saved only lives in memory until the next reload of the bouquets, so tell the user.
		if not self.flushBouquet(mutableList, bouquet):
			print("[ChannelSelection] Error: Saving the bouquet failed!")
			self.session.showError(_("Saving the bouquet failed!"))  # A toast, it can be shown while dialogs close.
			return False
		return True

	def isSubBouquetRef(self, ref):
		return bool(ref and ref.flags & eServiceReference.canDescent and not ref.flags & eServiceReference.isGroup and (self.getBouquetFilename(ref) or "").startswith(self.SUB_BOUQUET_PREFIX))

	def isFixedUserBouquetRef(self, ref):
		filename = self.getBouquetFilename(ref) or ""
		return any(filename.startswith(f"{self.USER_BOUQUET_PREFIX}{name}.") for name in self.FIXED_USER_BOUQUETS)

	def getFollowingRef(self, bouquet, ref):
		"""Return the entry after ref in this bouquet, or an invalid reference for the end of the list."""
		serviceList = eServiceCenter.getInstance().list(bouquet)
		content = list((serviceList and serviceList.getContent("R")) or [])
		for index, entry in enumerate(content):
			if entry == ref:
				return content[index + 1] if index + 1 < len(content) else eServiceReference()
		return eServiceReference()

	def getBouquetFilePath(self, filename):
		for directory in self.BOUQUET_SEARCH_DIRS:
			path = join(scopeConfig, directory, filename)
			if isfile(path):
				return path
		return None

	def getSubBouquetFilenames(self, bouquet, visited=None):
		"""Return the file names of all bouquets below this bouquet (all levels)."""
		visited = set() if visited is None else visited
		serviceList = eServiceCenter.getInstance().list(bouquet)
		for ref in (serviceList and serviceList.getContent("R")) or []:
			if ref.flags & eServiceReference.canDescent and not ref.flags & eServiceReference.isGroup:  # The links that eDVBDB follows.
				filename = self.getBouquetFilename(ref)
				if filename and filename not in visited:
					visited.add(filename)
					self.getSubBouquetFilenames(ref, visited)
		return visited

	def getLinkedBouquetFilenames(self):
		"""Return the file names of all bouquets that can be reached from bouquets.tv and bouquets.radio."""
		linked = set()
		for root in (multibouquet_tv_ref, multibouquet_radio_ref):
			self.getSubBouquetFilenames(root, linked)
		return linked

	def getParentBouquetFilenames(self, filename):
		"""Return one parent file name per link, including repeated links in the same bouquet."""
		parents = []
		visited = set()
		pending = [multibouquet_tv_ref, multibouquet_radio_ref]
		while pending:
			bouquet = pending.pop()
			serviceList = eServiceCenter.getInstance().list(bouquet)
			for ref in (serviceList and serviceList.getContent("R")) or []:
				if ref.flags & eServiceReference.canDescent:
					refFilename = self.getBouquetFilename(ref)
					if refFilename == filename:
						parents.append(self.getBouquetFilename(bouquet))
					if not ref.flags & eServiceReference.isGroup and refFilename and refFilename not in visited:
						visited.add(refFilename)
						pending.append(ref)
		return parents

	def readBouquetLinks(self, path):
		"""Yield the file name of each bouquet that is linked in this bouquet file, or None for a line that can't be interpreted."""
		with open(path, encoding="UTF-8", errors="replace") as file:
			for line in file:
				if search(r"^#SERVICE(?!:? \d+:0:)", line):  # A normal service has no flags.
					ref = eServiceReference(line[10 if line.startswith("#SERVICE:") else 9:].rstrip("\r\n"))
					if not ref.valid():
						yield None
					elif ref.flags & eServiceReference.canDescent:
						# Like eDVBDB::loadBouquet(), also accept a file name or path without "FROM BOUQUET".
						filename = (self.getBouquetFilename(ref) or ref.getPath()).rsplit("/", 1)[-1]
						yield None if filename in ("", ".", "..") or "FROM BOUQUET" in filename or "\ufffd" in filename else filename

	def getDeletedBouquetLinks(self, loaded, skipDamaged=False, moved=None):
		"""Return the file names of all bouquets below the user bouquets that are not loaded, or None if they can't be read completely.

		moved is an optional tuple (source, filename): also search for other links to this loaded bouquet than the one in source."""
		# These are the deleted user bouquets ("userbouquet.*.del"), which can be restored, and user bouquets that eDVBDB
		# neither loads nor renames because bouquets.tv or bouquets.radio has a damaged line. Nobody knows which bouquet
		# this line links, so bouquets.tv and bouquets.radio are checked as well.
		linked = set()
		try:
			pending = [join(scopeConfig, x) for x in listdir(scopeConfig) if x in ("bouquets.tv", "bouquets.radio") or x.startswith("userbouquet") and x.endswith((".del", ".tv", ".radio")) and x not in loaded]
			movedSource, movedFilename = moved or (None, None)
			while pending:
				path = pending.pop()
				ignored = loaded if path == join(scopeConfig, movedSource or "") else loaded - {movedFilename}
				for filename in set(self.readBouquetLinks(path)) - linked - ignored:
					if filename:
						linked.add(filename)
						linkedPath = self.getBouquetFilePath(filename)
						if linkedPath:
							pending.append(linkedPath)
					elif not skipDamaged:
						print(f"[ChannelSelection] Error: A link in '{path}' is damaged!")
						return None
		except OSError as err:
			print(f"[ChannelSelection] Error: Read the links of the deleted bouquets failed! ({err})")
			return None
		return linked

	def getBouquetPath(self, root, filename, visited=None):
		"""Return the references from below root down to the bouquet with this file name, or None if it is not found."""
		visited = set() if visited is None else visited
		serviceList = eServiceCenter.getInstance().list(root)
		for ref in (serviceList and serviceList.getContent("R")) or []:
			if ref.flags & eServiceReference.isDirectory and not ref.flags & eServiceReference.isGroup:
				refFilename = self.getBouquetFilename(ref)
				if refFilename == filename:
					return [ref]
				if refFilename and refFilename not in visited:
					visited.add(refFilename)
					path = self.getBouquetPath(ref, filename, visited)
					if path is not None:
						return [ref] + path
		return None

	def getFreeBouquetFilename(self, prefix, bouquetID, extension):
		existing = self.getLinkedBouquetFilenames()  # A link to a missing file must not be reused for a new bouquet.
		for directory in self.BOUQUET_SEARCH_DIRS:
			try:
				existing |= set(listdir(join(scopeConfig, directory)))
			except OSError:
				pass
		filename = f"{prefix}{bouquetID}{extension}"
		count = 1
		while filename in existing or f"{filename}.del" in existing:
			filename = f"{prefix}{bouquetID}_{count}{extension}"
			count += 1
		return filename

	def addSubBouquet(self, name):  # Add a new bouquet into the current bouquet, before the selected entry.
		mutableList = self.getMutableList()
		if mutableList is None:
			print("[ChannelSelection] The bouquet is not editable.")
			return
		if self.mode == MODE_TV:
			ref = eServiceReference(service_types_tv_ref)
			extension = ".tv"
		else:
			ref = eServiceReference(service_types_radio_ref)
			extension = ".radio"
		filename = self.getFreeBouquetFilename(self.SUB_BOUQUET_PREFIX, self.buildBouquetID(name), extension)
		ref.setPath(f"FROM BOUQUET \"{filename}\" ORDER BY bouquet")
		current = self.servicelist.getCurrent()
		if (mutableList.addService(ref, current) if current and current.valid() else mutableList.addService(ref)):
			print(f"[ChannelSelection] Add '{ref.toString()}' to the current bouquet failed!")
			return
		root = self.getRoot()
		if not self.saveBouquet(mutableList, root):
			mutableList.removeService(ref, False)
			return
		eDVBDB.getInstance().reloadBouquets()  # This creates the (still empty) bouquet in the database.
		serviceList = eServiceCenter.getInstance().list(ref)
		mutableBouquet = serviceList and serviceList.startEdit()
		if mutableBouquet:
			mutableBouquet.setListName(name)
			created = self.saveBouquet(mutableBouquet, ref)  # This writes the bouquet file.
		else:
			print(f"[ChannelSelection] Get mutable list for new created sub-bouquet '{filename}' failed!")
			self.session.showError(_("Saving the bouquet failed!"))
			created = False
		if not created:  # Without its file the link in the parent is broken, so remove it again.
			serviceList = eServiceCenter.getInstance().list(root)  # The reload invalidated the old mutable list.
			parentEdit = serviceList and serviceList.startEdit()
			if not parentEdit or parentEdit.removeService(ref, False) or not self.flushBouquet(parentEdit, root):
				print(f"[ChannelSelection] Error: Remove the link to the missing sub-bouquet '{filename}' failed!")
			eDVBDB.getInstance().reloadBouquets()
			self.servicelist.resetRoot()
			return
		if parentalControl.filesOpened and root.toCompareString() in parentalControl.blacklist:  # The new bouquet inherits the protection.
			parentalControl.addServiceToList(ref.toCompareString(), TYPE_BOUQUETSERVICE, parentalControl.blacklist)
		self.servicelist.resetRoot()
		self.servicelist.setCurrent(ref)

	def moveBouquet(self, ref, destination):  # Move a bouquet from the current list into another bouquet or to the top level.
		source = self.getRoot()
		servicePath = self.servicePath[:]
		index = self.servicelist.getCurrentIndex()
		filename = self.getBouquetFilename(ref)
		destinationFilename = self.getBouquetFilename(destination)
		if not source or not filename or not destinationFilename or destinationFilename == self.getBouquetFilename(source):
			return False
		if destinationFilename == filename or destinationFilename in self.getSubBouquetFilenames(ref):
			print(f"[ChannelSelection] The bouquet '{filename}' can't be moved into itself or into one of its sub-bouquets!")
			return False
		toTopLevel = destination == self.bouquet_root
		newFilename = filename
		if not toTopLevel and filename.startswith(self.USER_BOUQUET_PREFIX):  # See SUB_BOUQUET_PREFIX.
			if self.isFixedUserBouquetRef(ref):
				return False
			if self.getParentBouquetFilenames(filename) != [self.getBouquetFilename(source)]:  # removeService() removes only one link.
				return self.moveBouquetFailed(f"Can't rename '{filename}' because the source must contain the only link to it!")
			deletedLinks = self.getDeletedBouquetLinks(self.getLinkedBouquetFilenames(), moved=(self.getBouquetFilename(source), filename))
			if deletedLinks is None or filename in deletedLinks:  # It would be missing after the deleted bouquet is restored.
				return self.moveBouquetFailed(f"The bouquet '{filename}' is or can be linked from a deleted bouquet, so it can't be renamed!")
			bouquetID, extension = filename[len(self.USER_BOUQUET_PREFIX):].rsplit(".", 1)
			newFilename = self.getFreeBouquetFilename(self.SUB_BOUQUET_PREFIX, bouquetID, f".{extension}")
		oldPath = self.getBouquetFilePath(filename)
		if newFilename != filename and not oldPath:
			print(f"[ChannelSelection] The bouquet file '{filename}' was not found!")
			return False
		newRef = eServiceReference(ref)
		if newFilename != filename:
			newRef.setPath(ref.getPath().replace(f"\"{filename}\"", f"\"{newFilename}\""))
		serviceHandler = eServiceCenter.getInstance()
		destinationList = serviceHandler.list(destination)
		destinationEdit = destinationList and destinationList.startEdit()
		sourceEdit = self.getMutableList()
		if not destinationEdit or sourceEdit is None:
			print("[ChannelSelection] The bouquets are not editable.")
			return False
		sourceFilename = self.getBouquetFilename(source)
		following = self.getFollowingRef(source, ref)
		newPath = join(scopeConfig, newFilename)
		oldCompare = ref.toCompareString()
		newCompare = newRef.toCompareString()
		blacklist = parentalControl.blacklist
		protectionEdited = oldCompare in blacklist or destination.toCompareString() in blacklist
		protectionRenamed = newFilename != filename and TYPE_BOUQUET in blacklist.get(oldCompare, [])
		# An inherited protection is only released if the bouquet leaves a protected bouquet. If it is moved from a free one,
		# the protection was kept on purpose, see rebuildBlacklist().
		protectionLost = TYPE_BOUQUETSERVICE in blacklist.get(oldCompare, []) and source.toCompareString() in blacklist

		def rollback(message, renamed=True, added=True, destinationSaved=False):
			if added:  # An add fails if the destination already links the bouquet, that link has to stay.
				destinationEdit.removeService(newRef, False)
			if destinationSaved and not self.flushBouquet(destinationEdit, destination):
				print(f"[ChannelSelection] Restore '{destinationFilename}' failed!")
			if renamed and newFilename != filename:
				try:
					rename(newPath, oldPath)
				except OSError as err:
					print(f"[ChannelSelection] Rename '{newPath}' back to '{oldPath}' failed! ({err})")
			if protectionRenamed:
				parentalControl.removeServiceFromList(newCompare, TYPE_BOUQUET, blacklist)
				parentalControl.save()
			return self.moveBouquetFailed(message)

		# An own protection is saved with the file name. Save the new name first, so a failure never loses the protection.
		if protectionRenamed:
			parentalControl.addServiceToList(newCompare, TYPE_BOUQUET, blacklist)
			if not parentalControl.save():
				return rollback("Save the parental control blacklist failed!", renamed=False, added=False)
		if newFilename != filename:
			try:
				rename(oldPath, newPath)
			except OSError as err:
				return rollback(f"Rename '{oldPath}' to '{newPath}' failed! ({err})", renamed=False, added=False)
		# Save the destination first, so a failure never loses the bouquet.
		if destinationEdit.addService(newRef):
			return rollback(f"Add '{newRef.toString()}' to '{destinationFilename}' failed!", added=False)
		if not self.flushBouquet(destinationEdit, destination):
			return rollback(f"Save '{destinationFilename}' failed!")
		if sourceEdit.removeService(ref, False):  # False = keep the bouquet file, removeService() renames it to "*.del" by default.
			return rollback(f"Remove '{ref.toString()}' from '{sourceFilename}' failed!", destinationSaved=True)
		if not self.flushBouquet(sourceEdit, source):
			if sourceEdit.addService(ref, following):
				print(f"[ChannelSelection] Restore '{ref.toString()}' in '{sourceFilename}' failed!")
			return rollback(f"Save '{sourceFilename}' failed!", destinationSaved=True)
		eDVBDB.getInstance().reloadBouquets()
		self.updateSavedRoots(filename, newRef, destination, sourceFilename)
		if newFilename != filename:
			for protection in blacklist.pop(oldCompare, []):
				parentalControl.addServiceToList(newCompare, protection, blacklist)
		if protectionRenamed:
			parentalControl.save()  # If this fails, the file still has both names.
		if protectionEdited:
			movedServices = {}
			if protectionLost:
				parentalControl.serviceMethodWrapper(newCompare, parentalControl.addServiceToList, movedServices)
			parentalControl.rebuildBlacklist(movedServices)  # The bouquet can have a new inherited protection now.
		self.servicePath[:] = servicePath  # The parental control can have opened the list of the current service.
		self.setRoot(source)
		self.servicelist.moveToIndex(index)
		return True

	def moveBouquetFailed(self, message):
		print(f"[ChannelSelection] {message}")
		self.session.showError(_("Moving the bouquet failed!"))  # A toast, a modal MessageBox can't be opened while the menus close.
		return False

	def updateSavedRoots(self, filename, newRef, destination, sourceFilename):
		# A saved root is a list of references from the top level down to a bouquet ("root;bouquet;sub-bouquet;").
		# Entries from the moved bouquet on get the path of its new parent, the entries below it stay unchanged.
		# If another bouquet links the moved bouquet too, a saved root with this other bouquet is still valid.
		destinationPath = [] if destination == self.bouquet_root else self.getBouquetPath(self.bouquet_root, self.getBouquetFilename(destination))
		if destinationPath is None:
			print(f"[ChannelSelection] The path to '{self.getBouquetFilename(destination)}' was not found!")
			return
		renamed = self.getBouquetFilename(newRef) != filename  # No other bouquet links it then, and the old name does not exist any more.
		for item in (config.tv.lastroot, config.radio.lastroot, config.servicelist.startuproot):
			entries = [eServiceReference(x) for x in item.value.split(";") if x]
			for index in range(1, len(entries)):
				if self.getBouquetFilename(entries[index]) == filename and (renamed or self.getBouquetFilename(entries[index - 1]) == sourceFilename):
					entries[1:index + 1] = destinationPath + [newRef]
					item.value = f"{';'.join(x.toString() for x in entries)};"
					item.save()
					break

	def removeOrphanSubBouquets(self, candidates):
		# eBouquet::removeService() only renames the removed bouquet itself to "*.del", its own sub-bouquets stay as
		# unreachable files, and a "subbouquet.*.del" file can't be restored like a user bouquet (it is not linked
		# from bouquets.tv / bouquets.radio). So delete the removed sub-bouquet and all its sub-bouquets as soon as
		# they can't be reached any more.
		# A deleted user bouquet can be restored, so its sub-bouquets are kept until it is purged.
		# No reloadBouquets() here: it would invalidate a mutable list that move mode still holds.
		# The parent is already saved at this point, so a file that can't be deleted only stays as an unreachable file.
		loaded = self.getLinkedBouquetFilenames()
		deletedLinks = self.getDeletedBouquetLinks(loaded)
		if deletedLinks is None:  # Nobody knows if a deleted user bouquet still needs these files.
			self.session.showError(_("Removing the bouquet files failed!"))
			return False
		failed = []
		for filename in sorted({x for x in candidates if x.startswith(self.SUB_BOUQUET_PREFIX)} - loaded - deletedLinks):
			for path in [join(scopeConfig, x, filename) for x in self.BOUQUET_SEARCH_DIRS] + [join(scopeConfig, f"{filename}.del")]:
				if isfile(path):
					print(f"[ChannelSelection] Remove sub-bouquet file '{path}'.")
					try:
						remove(path)
					except OSError as err:
						print(f"[ChannelSelection] Error: Remove '{path}' failed! ({err})")
						failed.append(path)
		if failed:
			self.session.showError(_("Removing the bouquet files failed!"))  # The caller refreshes the service list.
		return not failed

	def copyCurrentToBouquetList(self):
		provider = ServiceReference(self.getCurrentSelection())
		providerName = provider.getServiceName()
		serviceHandler = eServiceCenter.getInstance()
		services = serviceHandler.list(provider.ref)
		self.addBouquet(providerName, services and services.getContent("R", True))

	def copyCurrentToStreamRelay(self):
		provider = ServiceReference(self.getCurrentSelection())
		serviceHandler = eServiceCenter.getInstance()
		services = serviceHandler.list(provider.ref)
		from Screens.InfoBarGenerics import streamrelay  # This must be here to prevent cycle imports.
		streamrelay.toggle(self.session.nav, services and services.getContent("R", True))

	def getRefsforProvider(self):
		provider = ServiceReference(self.getCurrentSelection())
		serviceHandler = eServiceCenter.getInstance()
		services = serviceHandler.list(provider.ref)
		return services and services.getContent("R", True)

	def removeAlternativeServices(self):
		cur_service = ServiceReference(self.getCurrentSelection())
		end = self.atEnd()
		root = self.getRoot()
		cur_root = root and ServiceReference(root)
		list = cur_service.list()
		first_in_alternative = list and list.getNext()
		if first_in_alternative:
			edit_root = cur_root and cur_root.list().startEdit()
			if edit_root:
				if not edit_root.addService(first_in_alternative, cur_service.ref):
					self.servicelist.addService(first_in_alternative, True)
					if cur_service.ref.toString() == self.lastservice.value:
						self.saveChannel(first_in_alternative)
					if self.startServiceRef and cur_service.ref == self.startServiceRef:
						self.startServiceRef = first_in_alternative
				else:
					print("[ChannelSelection] Couldn't add first alternative service to current root!")
			else:
				print("[ChannelSelection] Couldn't edit current root!")
		else:
			print("[ChannelSelection] Remove empty alternative list!")
		self.removeBouquet()
		if not end:
			self.servicelist.goLineUp()

	def removeBouquet(self):
		# refstr = self.getCurrentSelection().toString()  # DEBUG NOTE: This doesn't appear to be used.
		# pos = refstr.find("FROM BOUQUET \"")  # DEBUG NOTE: This doesn't appear to be used.
		# filename = None
		self.removeCurrentService(bouquet=True)

	def removeSatelliteService(self):
		current = self.getCurrentSelection()
		eDVBDB.getInstance().removeService(current)
		refreshServiceList()
		if not self.atEnd():
			self.servicelist.goLineUp()

	def removeSatelliteServices(self):
		current = self.getCurrentSelection()
		unsigned_orbpos = current.getUnsignedData(4) >> 16
		if unsigned_orbpos == 0xFFFF:
			messageText = _("Are you sure to remove all cable services?")
		elif unsigned_orbpos == 0xEEEE:
			messageText = _("Are you sure to remove all terrestrial services?")
		else:
			if unsigned_orbpos > 1800:
				unsigned_orbpos = 3600 - unsigned_orbpos
				direction = _("W")
			else:
				direction = _("E")
			# TRANSLATORS: Orbital position of the satellite, for example 19.2°E.
			messageText = _("Are you sure to remove all %d.%d%s%s services?") % (unsigned_orbpos / 10, unsigned_orbpos % 10, "\u00B0", direction)
		self.session.openWithCallback(self.removeSatelliteServicesCallback, MessageBox, messageText)

	def removeSatelliteServicesCallback(self, answer):
		if answer:
			currentIndex = self.servicelist.getCurrentIndex()
			current = self.getCurrentSelection()
			unsigned_orbpos = current.getUnsignedData(4) >> 16
			if unsigned_orbpos == 0xFFFF:
				eDVBDB.getInstance().removeServices(int("0xFFFF0000", 16) - 0x100000000)
			elif unsigned_orbpos == 0xEEEE:
				eDVBDB.getInstance().removeServices(int("0xEEEE0000", 16) - 0x100000000)
			else:
				curpath = current.getPath()
				idx = curpath.find("satellitePosition == ")
				if idx != -1:
					tmp = curpath[idx + 21:]
					idx = tmp.find(")")
					if idx != -1:
						satpos = int(tmp[:idx])
						eDVBDB.getInstance().removeServices(-1, -1, -1, satpos)
			refreshServiceList()
			if hasattr(self, "showSatellites"):
				self.showSatellites()
				self.servicelist.moveToIndex(currentIndex)
				if currentIndex != self.servicelist.getCurrentIndex():
					self.servicelist.instance.moveSelection(self.servicelist.instance.moveEnd)

	def startMarkedEdit(self, functionType):  # Multiple marked entry stuff (edit mode, later multiEPG selection).
		self.savedPath = self.servicePath[:]
		if functionType == EDIT_ALTERNATIVES:
			self.current_ref = self.getCurrentSelection()
			self.enterPath(self.current_ref)
		self.mutableList = self.getMutableList()
		self.mutableListRoot = self.getRoot()
		# Add all services from the current list to internal marked set in listboxServiceContent.
		self.clearMarks()  # This clears the internal marked set in the listboxServiceContent.
		if functionType == EDIT_ALTERNATIVES:
			self.bouquet_mark_edit = EDIT_ALTERNATIVES
		else:
			self.bouquet_mark_edit = EDIT_BOUQUET
			functionType = EDIT_BOUQUET if config.usage.multibouquet.value else EDIT_FAVORITE
		self.function = functionType
		self.buildTitle()
		self.__marked = self.servicelist.getRootServices()
		for x in self.__marked:
			self.servicelist.addMarked(eServiceReference(x))
		self["Service"].editmode = True

	def endMarkedEdit(self, abort):
		if not abort and self.mutableList is not None:
			new_marked = set(self.servicelist.getMarked())
			old_marked = set(self.__marked)
			removed = old_marked - new_marked
			added = new_marked - old_marked
			changed = False
			for x in removed:
				changed = True
				self.mutableList.removeService(eServiceReference(x))
			for x in added:
				changed = True
				self.mutableList.addService(eServiceReference(x))
			if added:
				parentalControl.bouquetsEdited(self.current_ref or self.savedPath[-1])
			if changed:
				if self.bouquet_mark_edit == EDIT_ALTERNATIVES and not new_marked and self.__marked:
					self.mutableList.addService(eServiceReference(self.__marked[0]))
				self.saveBouquet(self.mutableList, self.getRoot())
		self.__marked = []
		self.clearMarks()
		self.bouquet_mark_edit = EDIT_OFF
		self.mutableList = None
		self.function = EDIT_OFF
		self.buildTitle()
		# NOTE: self.servicePath is just a reference to servicePathTv or Radio so we never ever use the assignment operator in self.servicePath!
		del self.servicePath[:]  # Remove all elements.
		self.servicePath += self.savedPath  # Add saved elements.
		del self.savedPath
		self.setRoot(self.servicePath[-1])
		if self.current_ref:
			self.setCurrentSelection(self.current_ref)
			self.current_ref = None

	def clearMarks(self):
		self.servicelist.clearMarks()

	def doMark(self):
		ref = self.servicelist.getCurrent()
		if ref.flags & eServiceReference.canDescent and not ref.flags & eServiceReference.isGroup:  # A bouquet is not a service.
			return
		if self.servicelist.isMarked(ref):
			self.servicelist.removeMarked(ref)
		else:
			self.servicelist.addMarked(ref)

	def removeCurrentEntry(self, bouquet=False):
		ref = self.servicelist.getCurrent()
		if self.isSubBouquetRef(ref):  # A sub-bouquet can't be restored like a deleted user bouquet, so always ask.
			self.session.openWithCallback(boundFunction(self.removeCurrentEntryCallback, bouquet), MessageBox, f"{_('Are you sure to remove this bouquet and all its sub-bouquets?')}\n{ServiceReference(ref).getServiceName()}", default=False)
		elif self.confirmRemove:
			choiceList = [
				(_("Yes"), True),
				(_("No"), False),
				(_("Yes, and don't ask again for this session"), "never")
			]
			self.session.openWithCallback(boundFunction(self.removeCurrentEntryCallback, bouquet), MessageBox, _("Are you sure to remove this entry?"), list=choiceList)
		else:
			self.removeCurrentEntryCallback(bouquet, True)

	def removeCurrentEntryCallback(self, bouquet, answer):
		if answer:
			if answer == "never":
				self.confirmRemove = False
			if bouquet:
				self.removeBouquet()
			else:
				self.removeCurrentService()

	def removeCurrentService(self, bouquet=False):
		self.editMode = True
		ref = self.servicelist.getCurrent()
		mutableList = self.getMutableList()
		if ref.valid() and mutableList is not None:
			subBouquets = None
			if self.isSubBouquetRef(ref):
				subBouquets = self.getSubBouquetFilenames(ref) | {self.getBouquetFilename(ref)}
				following = self.getFollowingRef(self.getRoot(), ref)
			# A sub-bouquet can be linked from more than one bouquet, so removeService() must not rename its file to
			# "*.del". removeOrphanSubBouquets() deletes the files once nothing links them any more.
			if not mutableList.removeService(ref, subBouquets is None):
				if subBouquets:
					if not self.flushBouquet(mutableList, self.getRoot()):
						print(f"[ChannelSelection] Save the bouquet after removing '{ref.toString()}' failed!")
						mutableList.addService(ref, following)
						self.session.showError(_("Removing the bouquet failed!"))
						return
					self.removeOrphanSubBouquets(subBouquets)
				else:
					self.saveBouquet(mutableList, self.getRoot())  # FIXME: Don't flush on each single removed service.
				self.servicelist.removeCurrent()
				self.servicelist.resetRoot()
				playingref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
				if not bouquet and playingref and ref == playingref:
					try:
						doClose = not config.usage.servicelistpreview_mode.value or ref == self.session.nav.getCurrentlyPlayingServiceOrGroup()
					except Exception:
						doClose = False
					if self.startServiceRef is None and not doClose:
						self.startServiceRef = self.session.nav.getCurrentlyPlayingServiceOrGroup()
					ref = self.getCurrentSelection()
					if self.movemode and (self.isBasePathEqual(self.bouquet_root) or self.isUserBouquetRef(ref)):
						self.toggleMoveMarked()
					elif (ref.flags & eServiceReference.flagDirectory) == eServiceReference.flagDirectory:
						if parentalControl.isServicePlayable(ref, boundFunction(self.bouquetParentalControlCallback, self.servicePath[:]), self.session):
							self.enterPath(ref)
							self.gotoCurrentServiceOrProvider(ref)
					elif self.bouquet_mark_edit != EDIT_OFF:
						if not (self.bouquet_mark_edit == EDIT_ALTERNATIVES and ref.flags & eServiceReference.isGroup):
							self.doMark()
					elif not (ref.flags & eServiceReference.isMarker or ref.type == -1):
						root = self.getRoot()
						if not root or not (root.flags & eServiceReference.isGroup):
							self.zap(enable_pipzap=doClose, preview_zap=not doClose)
							self.asciiOff()

	def addServiceToBouquet(self, dest, service=None):
		mutableList = self.getMutableList(dest)
		if mutableList is not None:
			if service is None:  # Use current selected service.
				service = self.servicelist.getCurrent()
			if not mutableList.addService(service):
				self.saveBouquet(mutableList, dest if dest.valid() else self.getRoot())
				# Do some voodoo to check if current_root is equal to dest.
				cur_root = self.getRoot()
				str1 = cur_root and cur_root.toString() or -1
				str2 = dest.toString()
				pos1 = str1.find("FROM BOUQUET")
				pos2 = str2.find("FROM BOUQUET")
				if pos1 != -1 and pos2 != -1 and str1[pos1:] == str2[pos2:]:
					self.servicelist.addService(service)
				parentalControl.bouquetsEdited(dest)
				self.servicelist.resetRoot()

	def toggleMoveMode(self, select=False):
		self.editMode = True
		if self.movemode:
			if self.entry_marked:
				self.toggleMoveMarked()  # Unmark current entry.
			self.movemode = False
			self.saveBouquet(self.mutableList, self.getRoot())  # FIXME: Add check if changes was made.
			self.mutableList = None
			self.function = EDIT_OFF
			self.buildTitle()
			# print(f"[ChannelSelection] toggleMoveMode DEBUG: Setting title='{self.getTitle()}'.")
			self.servicelist.resetRoot()
			self.servicelist.setHideNumberMarker(config.usage.hide_number_markers.value)
			self.servicelist.setCurrent(self.servicelist.getCurrent())
		else:
			self.mutableList = self.getMutableList()
			self.mutableListRoot = self.getRoot()
			self.movemode = True
			select and self.toggleMoveMarked()
			self.function = EDIT_MOVE
			self.buildTitle()
			# print(f"[ChannelSelection] toggleMoveMode DEBUG: Setting title='{self.getTitle()}'.")
			self.servicelist.setCurrent(self.servicelist.getCurrent())
		self["Service"].editmode = True

	def handleEditCancel(self):
		if self.movemode:  # Move mode active?
			self.toggleMoveMode()  # Disable move mode.
		elif self.bouquet_mark_edit != EDIT_OFF:
			self.endMarkedEdit(True)  # Abort edit mode.

	def toggleMoveMarked(self):
		if self.entry_marked:
			self.servicelist.setCurrentMarked(False)
			self.entry_marked = False
			self.pathChangeDisabled = False  # Re-enable path change.
		else:
			self.servicelist.setCurrentMarked(True)
			self.entry_marked = True
			self.pathChangeDisabled = True  # No path change allowed in move mode.

	def doContext(self):
		self.session.openWithCallback(self.exitContext, ChannelContextMenu, self)

	def exitContext(self, close=False):
		entry = self["list"]
		entry.setFontsize()
		entry.setItemsPerPage()
		# entry.setMode("MODE_TV") # disabled because there is something wrong
		# entry.setMode("MODE_TV") automatically sets "hide number marker" to
		# the config.usage.hide_number_markers.value so when we are in "move mode"
		# we need to force display of the markers here after entry.setMode("MODE_TV")
		# has run. If entry.setMode("MODE_TV") were ever removed above,
		# "self.servicelist.setHideNumberMarker(False)" could be moved
		# directly to the "else" clause of "def toggleMoveMode".
		if self.movemode:
			self.servicelist.setHideNumberMarker(False)
		if close:
			self.cancel()


class ChannelContextMenu(Screen):
	def __init__(self, session, csel):
		def appendWhenValid(current, menu, args, level=0, key="bullet"):
			if current and current.valid() and level <= config.usage.setup_level.index:
				menu.append(ChoiceEntryComponent(key, args))

		Screen.__init__(self, session, enableHelp=True)
		self.setTitle(_("Channel Selection Context Menu"))
		# raise Exception("[ChannelSelection] We need a better summary screen here!")
		self.csel = csel
		self.bsel = None
		if self.isProtected():
			self.onFirstExecBegin.append(boundFunction(self.session.openWithCallback, self.protectResult, PinInput, pinList=[x.value for x in config.ParentalControl.servicepin], triesEntry=config.ParentalControl.retries.servicepin, title=_("Please enter the correct pin code"), windowTitle=_("Enter pin code")))
		self["key_red"] = StaticText(_("Cancel"))
		self["key_green"] = StaticText(_("Select"))
		self["key_yellow"] = StaticText()  # IanSav: Only one button is required for this functionality!
		self["key_blue"] = StaticText()
		self["key_menu"] = StaticText("MENU")
		self["actions"] = HelpableActionMap(self, ["SelectCancelActions", "MenuActions", "NumberActions"], {
			"cancel": (self.keyCancel, _("Cancel and exit the context menu")),
			"select": (self.keySelect, _("Select the currently highlighted action")),
			"menu": (self.keySetup, _("Open the Channel Selection Settings screen")),
			"0": (self.reloadServices, _("Reload all services from disk")),
			"1": (self.keyAddBouquet, _("Add a new bouquet")),
			"2": (self.renameEntry, _("Rename the selected service")),
			"3": (self.findCurrentlyPlayed, _("Find the service currently playing")),
			"4": (self.showSubservices, _("Show subservices of the active service")),
			"5": (self.addServiceToBouquetOrAlternative, _("Add the selected service to a bouquet or alternative")),
			"6": (self.toggleMoveModeSelect, _("Toggle move mode")),
			"7": (self.showMarkerInputBox, _("Add a new marker before the current service")),
			"8": (self.removeEntry, _("Remove the selected service"))
			# "9": Available for use.
		}, prio=0, description=_("Channel Selection Context Menu Actions"))
		self["mainAction"] = HelpableActionMap(self, ["ColorActions"], {
			"yellow": (self.playMain, _("Play selected service on the main screen"))
		}, prio=0, description=_("Channel Selection Context Menu Actions"))
		self["mainAction"].setEnabled(False)
		self["pipAction"] = HelpableActionMap(self, ["ColorActions"], {
			"blue": (self.showServiceInPiP, _("Play selected service in a PiP window"))
		}, prio=0, description=_("Channel Selection Context Menu Actions"))
		self["pipAction"].setEnabled(False)
		self["navigationActions"] = HelpableActionMap(self, ["NavigationActions"], {
			"top": (self.keyTop, _("Move to the first line / screen")),
			"pageUp": (self.keyPageUp, _("Move up a screen")),
			"up": (self.keyUp, _("Move up a line")),
			"down": (self.keyDown, _("Move down a line")),
			"pageDown": (self.keyPageDown, _("Move down a screen")),
			"bottom": (self.keyBottom, _("Move to the last line / screen"))
		}, prio=0, description=_("Channel Selection Context Menu Navigation Actions"))
		self.removeFunction = False
		self.addFunction = False
		self.bouquetInputFunction = self.showBouquetInputBox  # Inside a bouquet the key 1 adds a sub-bouquet.
		self.pipAvailable = False
		current = csel.getCurrentSelection()
		current_root = csel.getRoot()
		current_sel_path = current.getPath()
		current_sel_flags = current.flags
		inBouquetRootList = current_root and "FROM BOUQUET \"bouquets." in current_root.getPath()  # FIXME: Hack.
		inAlternativeList = current_root and "FROM BOUQUET \"alternatives" in current_root.getPath()
		self.inBouquet = csel.getMutableList() is not None
		haveBouquets = config.usage.multibouquet.value
		self.subservices = csel.getSubservices(current)
		self.parentalControlEnabled = config.ParentalControl.servicepinactive.value
		menu = []
		menu.append(ChoiceEntryComponent(key="menu", text=(_("Settings"), boundFunction(self.keySetup))))
		if self.session.nav.currentlyPlayingServiceReference and not (current_sel_path or current_sel_flags & (eServiceReference.isDirectory | eServiceReference.isMarker)):
			if self.session.nav.currentlyPlayingServiceReference == current:
				appendWhenValid(current, menu, (_("Show Service Information"), boundFunction(self.showServiceInformations, None)), level=2)
			else:
				appendWhenValid(current, menu, (_("Show Transponder Information"), boundFunction(self.showServiceInformations, current)), level=2)
		if self.subservices and not csel.isSubservices():
			appendWhenValid(current, menu, (_("Show Subservices Of Active Service"), self.showSubservices), key="4")
		if csel.bouquet_mark_edit == EDIT_OFF and not csel.entry_marked:
			if not inBouquetRootList:
				isPlayable = not (current_sel_flags & (eServiceReference.isMarker | eServiceReference.isDirectory))
				if isPlayable:
					for plugin in plugins.getPlugins(PluginDescriptor.WHERE_CHANNEL_CONTEXT_MENU):
						if plugin.serviceFilter is None or plugin.serviceFilter(current):
							appendWhenValid(current, menu, (plugin.name, boundFunction(self.runPlugin, plugin)))
					if config.servicelist.startupservice.value == self.csel.getCurrentSelection().toString():
						appendWhenValid(current, menu, (_("Unset As Startup Service"), self.unsetStartupService))
					else:
						appendWhenValid(current, menu, (_("Set As Startup Service"), self.setStartupService))
					if self.parentalControlEnabled:
						if parentalControl.getProtectionLevel(csel.getCurrentSelection().toCompareString()) == -1:
							appendWhenValid(current, menu, (_("Add To Parental Protection"), boundFunction(self.addParentalProtection, csel.getCurrentSelection())))
						else:
							appendWhenValid(current, menu, (_("Remove From Parental Protection"), boundFunction(self.removeParentalProtection, csel.getCurrentSelection())))
						if config.ParentalControl.hideBlacklist.value and not parentalControl.sessionPinCached and config.ParentalControl.storeservicepin.value != "never":
							appendWhenValid(current, menu, (_("Unhide Parental Control Services"), boundFunction(self.unhideParentalServices)))
					if BoxInfo.getItem("3DMode"):
						if eDVBDB.getInstance().getFlag(eServiceReference(current.toString())) & FLAG_IS_DEDICATED_3D:
							appendWhenValid(current, menu, (_("Unmark As Dedicated 3D Service"), self.removeDedicated3DFlag))
						else:
							appendWhenValid(current, menu, (_("Mark As Dedicated 3D Service"), self.addDedicated3DFlag))

					if BoxInfo.getItem("HAVEINITCAM"):
						if Screens.InfoBar.InfoBar.instance.checkStreamrelay(current):
							appendWhenValid(current, menu, (_("Play Service Without Stream Relay"), self.toggleStreamrelay))
						else:
							appendWhenValid(current, menu, (_("Play Service With Stream Relay"), self.toggleStreamrelay))
						if config.misc.autocamEnabled.value and Screens.InfoBar.InfoBar.instance.checkCrypt(current):
							appendWhenValid(current, menu, (_("Define Softcam For This Service"), self.selectCam))

					if eDVBDB.getInstance().getFlag(eServiceReference(current.toString())) & FLAG_HIDE_VBI:
						appendWhenValid(current, menu, (_("Show VBI Line For This Service"), self.removeHideVBIFlag))
					else:
						appendWhenValid(current, menu, (_("Hide VBI Line For This Service"), self.addHideVBIFlag))
					if eDVBDB.getInstance().getFlag(eServiceReference(current.toString())) & FLAG_CENTER_DVB_SUBS:
						appendWhenValid(current, menu, (_("Don't Center DVB Subs On This Service"), self.removeCenterDVBSubsFlag))
					else:
						appendWhenValid(current, menu, (_("Center DVB Subs On This Service"), self.addCenterDVBSubsFlag))

					if BoxInfo.getItem("AISubs"):
						if eDVBDB.getInstance().getFlag(eServiceReference(current.toString())) & FLAG_NO_AI_TRANSLATION:
							appendWhenValid(current, menu, (_("Translate Subs On This Service"), self.removeNoAITranslationFlag))
						else:
							appendWhenValid(current, menu, (_("Don't Translate Subs On This Service"), self.addNoAITranslationFlag))

					if not csel.isSubservices():
						# ATSC services use a source ID in data[7] and a separate EIT reader.
						if current.type == eServiceReference.idDVB and not current_sel_path and not current_sel_flags & eServiceReference.isGroup and not current.getUnsignedData(7):
							eitDisabled = bool(eDVBDB.getInstance().getFlag(current) & FLAG_DISABLE_BROADCAST_EIT)
							label = _("Enable Broadcast EIT for This Service") if eitDisabled else _("Disable Broadcast EIT for This Service")
							appendWhenValid(current, menu, (label, boundFunction(self.setBroadcastEIT, [current], eitDisabled)))
						if haveBouquets:
							bouquets = self.csel.getBouquetList()
							if bouquets is not None and len(bouquets) == 1:  # Only read all bouquets if the sub-bouquets matter.
								bouquets = self.csel.getBouquetList(recursive=True)
							if bouquets is None:
								bouquetCnt = 0
							else:
								bouquetCnt = len(bouquets)
							if not self.inBouquet or bouquetCnt > 1:
								appendWhenValid(current, menu, (_("Add Service To Bouquet"), self.addServiceToBouquetSelected), key="5")
								self.addFunction = self.addServiceToBouquetSelected
							if not self.inBouquet:
								appendWhenValid(current, menu, (_("Remove Entry"), self.removeEntry), key="8")
								self.removeFunction = self.removeSatelliteService
						else:
							if not self.inBouquet:
								appendWhenValid(current, menu, (_("Add Service To Favorites"), self.addServiceToBouquetSelected), key="5")
								self.addFunction = self.addServiceToBouquetSelected
					if BoxInfo.getItem("PIPAvailable"):
						if not self.parentalControlEnabled or parentalControl.getProtectionLevel(csel.getCurrentSelection().toCompareString()) == -1:
							if self.csel.dopipzap:
								appendWhenValid(current, menu, (_("Play In Main Window"), self.playMain), key="yellow")
								self["key_yellow"].setText(_("Play in Main"))
								self["key_blue"].setText("")
								self["mainAction"].setEnabled(True)
								self["pipAction"].setEnabled(False)
							else:
								appendWhenValid(current, menu, (_("Play In PiP Window"), self.showServiceInPiP), key="blue")
								self["key_yellow"].setText("")
								self["key_blue"].setText(_("Play in PiP"))
								self["mainAction"].setEnabled(False)
								self["pipAction"].setEnabled(True)
					appendWhenValid(current, menu, (_("Find Currently Playing Service"), self.findCurrentlyPlayed), key="3")
				else:
					if "FROM SATELLITES" in current_root.getPath() and current and _("Services") in eServiceCenter.getInstance().info(current).getName(current):
						unsigned_orbpos = current.getUnsignedData(4) >> 16
						if unsigned_orbpos == 0xFFFF:
							appendWhenValid(current, menu, (_("Remove Cable Services"), self.removeSatelliteServices))
						elif unsigned_orbpos == 0xEEEE:
							appendWhenValid(current, menu, (_("Remove Terrestrial Services"), self.removeSatelliteServices))
						else:
							appendWhenValid(current, menu, (_("Remove Satellite Services"), self.removeSatelliteServices))
					if current.type == eServiceReference.idDVB and "(provider ==" in current_sel_path:
						services = self.getEITServices()
						disabledCount = len([x for x in services if eDVBDB.getInstance().getFlag(x) & FLAG_DISABLE_BROADCAST_EIT])
						if disabledCount < len(services):
							appendWhenValid(current, menu, (_("Disable Broadcast EIT for This Provider"), boundFunction(self.setBroadcastEIT, services, False)))
						if disabledCount:
							appendWhenValid(current, menu, (_("Enable Broadcast EIT for This Provider"), boundFunction(self.setBroadcastEIT, services, True)))
					if haveBouquets:
						if not self.inBouquet and "PROVIDERS" not in current_sel_path:
							appendWhenValid(current, menu, (_("Copy To Bouquet"), self.copyCurrentToBouquetList))
							if BoxInfo.getItem("HAVEINITCAM"):
								appendWhenValid(current, menu, (_("Copy To Stream Relay"), self.copyCurrentToStreamRelay))
								if config.misc.autocamEnabled.value:
									appendWhenValid(current, menu, (_("Define Softcam For This Provider"), self.selectCamProvider))
					if (f"flags == {FLAG_SERVICE_NEW_FOUND}") in current_sel_path:
						appendWhenValid(current, menu, (_("Remove All New Found Flags"), self.removeAllNewFoundFlags))
				if self.inBouquet:
					appendWhenValid(current, menu, (_("Rename Entry"), self.renameEntry), key="2")
					if not inAlternativeList:
						appendWhenValid(current, menu, (_("Remove Entry"), self.removeEntry), key="8")
						self.removeFunction = self.removeCurrentService
				if current_root and (f"flags == {FLAG_SERVICE_NEW_FOUND}") in current_root.getPath():
					appendWhenValid(current, menu, (_("Remove New Found Flag"), self.removeNewFoundFlag))
			else:
				if self.parentalControlEnabled:
					if parentalControl.getProtectionLevel(csel.getCurrentSelection().toCompareString()) == -1:
						appendWhenValid(current, menu, (_("Add Bouquet To Parental Protection"), boundFunction(self.addParentalProtection, csel.getCurrentSelection())))
					else:
						appendWhenValid(current, menu, (_("Remove Bouquet From Parental Protection"), boundFunction(self.removeParentalProtection, csel.getCurrentSelection())))
				menu.append(ChoiceEntryComponent(key="1", text=(_("Add Bouquet"), self.showBouquetInputBox)))
				appendWhenValid(current, menu, (_("Rename Entry"), self.renameEntry), key="2")
				appendWhenValid(current, menu, (_("Remove Entry"), self.removeEntry), key="8")
				self.removeFunction = self.removeBouquet
				for file in listdir(scopeConfig):
					if file.startswith("userbouquet") and file.endswith(".del"):
						appendWhenValid(current, menu, (_("Purge Deleted User Bouquets"), self.purgeDeletedBouquets))
						appendWhenValid(current, menu, (_("Restore Deleted User Bouquets"), self.restoreDeletedBouquets))
						break
		if self.inBouquet:  # Current list is editable?
			if csel.bouquet_mark_edit == EDIT_OFF:
				if csel.movemode:
					appendWhenValid(current, menu, (_("Disable Move Mode"), self.toggleMoveMode), key="6")
				else:
					appendWhenValid(current, menu, (_("Enable Move Mode"), self.toggleMoveMode), level=1, key="6")
				if haveBouquets and not csel.entry_marked and not csel.movemode and current_root and not (current_root.flags & eServiceReference.isGroup) and current_sel_flags & eServiceReference.isDirectory and csel.isUserBouquetRef(current) and not csel.isFixedUserBouquetRef(current):
					appendWhenValid(current, menu, (_("Move To Bouquet"), self.moveBouquetSelected))
				if not csel.entry_marked and not inBouquetRootList and current_root and not (current_root.flags & eServiceReference.isGroup):
					if current.type != -1:
						menu.append(ChoiceEntryComponent(key="7", text=(_("Add Marker To Bouquet"), self.showMarkerInputBox)))
					if BoxInfo.getItem("HDMIin"):
						appendWhenValid(current, menu, (_("Add HDMI-IN To Bouquet"), self.showHDMIInInputBox))
					if haveBouquets and not csel.movemode:
						menu.append(ChoiceEntryComponent(key="1", text=(_("Add Sub-Bouquet"), self.showSubBouquetInputBox)))
						self.bouquetInputFunction = self.showSubBouquetInputBox
					if not csel.movemode:
						if haveBouquets:
							appendWhenValid(current, menu, (_("Enable Bouquet Edit"), self.bouquetMarkStart))
						else:
							appendWhenValid(current, menu, (_("Enable Favorite Edit"), self.bouquetMarkStart))
					if current_sel_flags & eServiceReference.isGroup:
						appendWhenValid(current, menu, (_("Edit Alternatives"), self.editAlternativeServices), level=2)
						appendWhenValid(current, menu, (_("Show Alternatives"), self.showAlternativeServices), level=2)
						appendWhenValid(current, menu, (_("Remove All Alternatives"), self.removeAlternativeServices), level=2)
					elif not current_sel_flags & (eServiceReference.isMarker | eServiceReference.isDirectory | eServiceReference.canDescent):  # No alternatives for a sub-bouquet.
						appendWhenValid(current, menu, (_("Add Alternatives"), self.addAlternativeServices), level=2)
			else:
				if csel.bouquet_mark_edit == EDIT_BOUQUET:
					if haveBouquets:
						appendWhenValid(current, menu, (_("End Bouquet Edit"), self.bouquetMarkEnd))
						appendWhenValid(current, menu, (_("Abort Bouquet Edit"), self.bouquetMarkAbort))
					else:
						appendWhenValid(current, menu, (_("End Favorites Edit"), self.bouquetMarkEnd))
						appendWhenValid(current, menu, (_("Abort Favorites Edit"), self.bouquetMarkAbort))
					if current_sel_flags & eServiceReference.isMarker:
						appendWhenValid(current, menu, (_("Rename Entry"), self.renameEntry), key="2")
						appendWhenValid(current, menu, (_("Remove Entry"), self.removeEntry), key="8")
						self.removeFunction = self.removeCurrentService
				else:
					appendWhenValid(current, menu, (_("End Alternatives Edit"), self.bouquetMarkEnd))
					appendWhenValid(current, menu, (_("Abort Alternatives Edit"), self.bouquetMarkAbort))
		menu.append(ChoiceEntryComponent(key="0", text=(_("Reload Services"), self.reloadServices)))
		self["menu"] = ChoiceList(menu)
		self.onLayoutFinish.append(self.layoutFinished)

	def isProtected(self):
		return self.csel.protectContextMenu and config.ParentalControl.setuppinactive.value and config.ParentalControl.config_sections.context_menus.value

	def protectResult(self, answer):
		if answer:
			self.csel.protectContextMenu = False
		elif answer is not None:
			self.session.openWithCallback(self.close, MessageBox, _("The PIN code entered is incorrect!"), MessageBox.TYPE_ERROR)
		else:
			self.close()

	def layoutFinished(self):
		self["menu"].enableAutoNavigation(False)

	def keyCancel(self, dummy=False):
		self.close(False)

	def keySelect(self):
		self["menu"].getCurrent()[0][1]()

	def keySetup(self):
		self.session.openWithCallback(self.keyCancel, ChannelSelectionSetup)

	def keyTop(self):
		self["menu"].goTop()

	def keyPageUp(self):
		self["menu"].goPageUp()

	def keyUp(self):
		self["menu"].goLineUp()

	def keyDown(self):
		self["menu"].goLineDown()

	def keyPageDown(self):
		self["menu"].goPageDown()

	def keyBottom(self):
		self["menu"].goBottom()

	def addDedicated3DFlag(self):
		eDVBDB.getInstance().addFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_IS_DEDICATED_3D)
		eDVBDB.getInstance().reloadBouquets()
		self.set3DMode(True)
		self.close()

	def removeDedicated3DFlag(self):
		eDVBDB.getInstance().removeFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_IS_DEDICATED_3D)
		eDVBDB.getInstance().reloadBouquets()
		self.set3DMode(False)
		self.close()

	def set3DMode(self, value):
		if config.osd.threeDmode.value == "auto" and self.session.nav.currentlyPlayingServiceReference == self.csel.getCurrentSelection():
			from Screens.VideoMode import applySettings  # This needs to be here as VideoMode has a circular import!
			applySettings(value and "sidebyside" or config.osd.threeDmode.value)

	def toggleStreamrelay(self):
		from Screens.InfoBarGenerics import streamrelay  # This must be here to prevent cycle imports.
		streamrelay.toggle(self.session.nav, self.csel.getCurrentSelection())
		self.csel.refreshServiceListTimer = eTimer()
		self.csel.refreshServiceListTimer.callback.append(self.csel.servicelist.resetRoot)
		self.csel.refreshServiceListTimer.start(100, True)
		self.close()

	def selectCamProvider(self):
		def selectCamProvidercallback(answer):
			if answer:
				autocam.selectCams(services, answer)
			self.close()

		service = self.csel.getCurrentSelection()
		if service:
			name = service.getName()
			services = self.csel.getRefsforProvider()
			if services:
				from Screens.InfoBarGenerics import autocam  # This must be here to prevent cycle imports.
				cams = BoxInfo.getItem("Softcams")
				if len(cams) > 2 and "None" in cams:
					choiceList = []
					currentcam = BoxInfo.getItem("CurrentSoftcam")
					defaultcam = config.misc.autocamDefault.value
					for idx, cam in enumerate(cams):
						desc = cam
						if cam == currentcam:
							desc = f"{desc} ({_('Current')})"
						if cam == defaultcam:
							desc = f"{desc} ({_('Default')})"
						if cam == "None":
							desc = _("Remove")
						choiceList.append((desc, cam))
					if choiceList:
						message = _("Select the Softcam for '%s'") % name
						self.session.openWithCallback(selectCamProvidercallback, MessageBox, message, list=choiceList)

	def selectCam(self):
		def selectCamcallback(answer):
			if answer:
				autocam.selectCam(self.session.nav, service, answer)
			self.close()

		service = self.csel.getCurrentSelection()
		if service:
			from Screens.InfoBarGenerics import autocam  # This must be here to prevent cycle imports.
			cams = BoxInfo.getItem("Softcams")
			if len(cams) > 2 and "None" in cams:
				channelcam = autocam.getCam(service)
				choiceList = []
				currentcam = BoxInfo.getItem("CurrentSoftcam")
				defaultcam = config.misc.autocamDefault.value
				channelcamidx = -1
				defaultcamidx = 0
				for idx, cam in enumerate(cams):
					desc = cam
					if cam == currentcam:
						desc = f"{desc} ({_('Current')})"
						defaultcamidx = idx
					if cam == defaultcam:
						desc = f"{desc} ({_('Default')})"
					if channelcam == cam:
						channelcamidx = idx
					if cam == "None":
						desc = _("Remove")
					choiceList.append((desc, cam))
				if choiceList:
					if channelcamidx == -1:
						channelcamidx = defaultcamidx
					name = self.getCurrentSelectionName()
					message = _("Select the Softcam for '%s'") % name
					self.session.openWithCallback(selectCamcallback, MessageBox, message, list=choiceList, default=channelcamidx)

	def addHideVBIFlag(self):
		eDVBDB.getInstance().addFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_HIDE_VBI)
		eDVBDB.getInstance().reloadBouquets()
		self.close()

	def removeHideVBIFlag(self):
		eDVBDB.getInstance().removeFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_HIDE_VBI)
		eDVBDB.getInstance().reloadBouquets()
		self.close()

	def addCenterDVBSubsFlag(self):
		eDVBDB.getInstance().addFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_CENTER_DVB_SUBS)
		eDVBDB.getInstance().reloadBouquets()
		config.subtitles.dvb_subtitles_centered.value = True
		self.close()

	def removeCenterDVBSubsFlag(self):
		eDVBDB.getInstance().removeFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_CENTER_DVB_SUBS)
		eDVBDB.getInstance().reloadBouquets()
		config.subtitles.dvb_subtitles_centered.value = False
		self.close()

	def addNoAITranslationFlag(self):
		eDVBDB.getInstance().addFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_NO_AI_TRANSLATION)
		eDVBDB.getInstance().reloadBouquets()
		self.close()

	def removeNoAITranslationFlag(self):
		eDVBDB.getInstance().removeFlag(eServiceReference(self.csel.getCurrentSelection().toString()), FLAG_NO_AI_TRANSLATION)
		eDVBDB.getInstance().reloadBouquets()
		self.close()

	def getEITServices(self):
		# ATSC services use a source ID in data[7] and a separate EIT reader.
		return [x for x in self.csel.getRefsforProvider() or [] if x.type == eServiceReference.idDVB and not x.getPath() and not x.getUnsignedData(7)]

	def setBroadcastEIT(self, services, enabled):
		database = eDVBDB.getInstance()
		setFlag = database.removeFlag if enabled else database.addFlag
		for service in services:
			setFlag(service, FLAG_DISABLE_BROADCAST_EIT)
		database.saveServicelist()
		self.close()

	def addServiceToBouquetOrAlternative(self):
		if self.addFunction:
			self.addFunction()
		else:
			return 0

	def getCurrentSelectionName(self):
		cur = self.csel.getCurrentSelection()
		if cur and cur.valid():
			name = ServiceReference(cur).getServiceName()
			name = name.replace("\xc2\x86", "").replace("\xc2\x87", "")
			return name
		return ""

	def removeEntry(self):
		ref = self.csel.servicelist.getCurrent()
		if self.removeFunction and ref and ref.valid():
			if self.csel.isSubBouquetRef(ref):
				# A sub-bouquet can't be restored like a deleted user bouquet, so always ask.
				self.session.openWithCallback(self.removeFunction, MessageBox, f"{_('Are you sure to remove this bouquet and all its sub-bouquets?')}\n{self.getCurrentSelectionName()}", default=False)
			elif self.csel.confirmRemove:
				choiceList = [
					(_("Yes"), True),
					(_("No"), False),
					(_("Yes, and don't ask again for this session"), "never")
				]
				self.session.openWithCallback(self.removeFunction, MessageBox, f"{_('Are you sure to remove this entry?')}\n{self.getCurrentSelectionName()}", list=choiceList)
			else:
				self.removeFunction(True)
		else:
			return 0

	def removeCurrentService(self, answer):
		if answer:
			if answer == "never":
				self.csel.confirmRemove = False
			self.csel.removeCurrentService()
			self.close()

	def removeSatelliteService(self, answer):
		if answer:
			if answer == "never":
				self.csel.confirmRemove = False
			self.csel.removeSatelliteService()
			self.close()

	def removeBouquet(self, answer):
		if answer:
			self.csel.removeBouquet()
			eDVBDB.getInstance().reloadBouquets()
			self.close()

	def purgeDeletedBouquets(self):
		self.session.openWithCallback(self.purgeDeletedBouquetsCallback, MessageBox, _("Are you sure to purge all deleted user bouquets?"))

	def purgeDeletedBouquetsCallback(self, answer):
		if answer:
			# A damaged line must not block the purge for ever. Nobody knows which bouquet it links, so that file just stays.
			subBouquets = self.csel.getDeletedBouquetLinks(self.csel.getLinkedBouquetFilenames(), skipDamaged=True)
			if subBouquets is None:  # Keep all files, so the next try can find the sub-bouquets too.
				self.session.showError(_("Removing the bouquet files failed!"))
				self.close()
				return
			failed = False
			for file in listdir(scopeConfig):
				if file.startswith("userbouquet") and file.endswith(".del"):
					file = join(scopeConfig, file)
					print(f"[ChannelSelection] Permanently remove file '{file}'.")
					try:
						remove(file)
					except OSError as err:  # The file still links its sub-bouquets, so they are kept and it can be restored.
						print(f"[ChannelSelection] Error: Remove '{file}' failed! ({err})")
						failed = True
			if self.csel.removeOrphanSubBouquets(subBouquets) and failed:  # It shows its own errors.
				self.session.showError(_("Removing the bouquet files failed!"))
			self.close()

	def restoreDeletedBouquets(self):
		for file in listdir(scopeConfig):
			if file.startswith("userbouquet") and file.endswith(".del"):
				file = join(scopeConfig, file)
				print(f"[ChannelSelection] Restore file '{file[:-4]}'.")
				rename(file, file[:-4])
		eDVBDBInstance = eDVBDB.getInstance()
		eDVBDBInstance.setLoadUnlinkedUserbouquets(True)
		eDVBDBInstance.reloadBouquets()
		eDVBDBInstance.setLoadUnlinkedUserbouquets(config.misc.load_unlinked_userbouquets.value)
		parentalControl.bouquetsEdited()
		refreshServiceList()
		self.csel.showFavourites()
		self.close()

	def playMain(self):
		sel = self.csel.getCurrentSelection()
		if sel and sel.valid() and self.csel.dopipzap and (not self.parentalControlEnabled or parentalControl.getProtectionLevel(self.csel.getCurrentSelection().toCompareString()) == -1):
			self.csel.zap()
			self.csel.setCurrentSelection(sel)
			self.close(True)
		else:
			return 0

	def reloadServices(self):
		eDVBDB.getInstance().reloadServicelist()
		eDVBDB.getInstance().reloadBouquets()
		parentalControl.bouquetsEdited()
		self.session.openWithCallback(self.close, MessageBox, _("The service list is reloaded."), MessageBox.TYPE_INFO, timeout=5)

	def showServiceInformations(self, current):
		from Screens.Information import InformationService  # The import needs to be here to prevent a cyclic import.
		self.session.open(InformationService, current)

	def showSubservices(self):
		self.csel.enterSubservices(self.csel.getCurrentSelection(), self.subservices)
		self.close()

	def setStartupService(self):
		self.session.openWithCallback(self.setStartupServiceCallback, MessageBox, _("Set startup service"), list=[(_("Only on startup"), "startup"), (_("Also on standby"), "standby")])

	def setStartupServiceCallback(self, answer):
		if answer:
			config.servicelist.startupservice.value = self.csel.getCurrentSelection().toString()
			path = ";".join([x.toString() for x in self.csel.servicePath])
			config.servicelist.startuproot.value = path
			config.servicelist.startupmode.value = config.servicelist.lastmode.value
			config.servicelist.startupservice_onstandby.value = answer == "standby"
			config.servicelist.save()
			configfile.save()
			self.close()

	def unsetStartupService(self):
		config.servicelist.startupservice.value = ""
		config.servicelist.startupservice_onstandby.value = False
		config.servicelist.save()
		configfile.save()
		self.close()

	def setStartupServiceStandby(self):
		config.servicelist.startupservice_standby.value = self.csel.getCurrentSelection().toString()
		config.servicelist.save()
		configfile.save()
		self.close()

	def unsetStartupServiceStandby(self):
		config.servicelist.startupservice_standby.value = ""
		config.servicelist.save()
		configfile.save()
		self.close()

	def showBouquetInputBox(self):
		self.session.openWithCallback(self.bouquetInputCallback, VirtualKeyboard, title=_("Please enter a name for the new bouquet"), text="bouquetname", maxSize=False, visibleWidth=56, type=Input.TEXT)

	def bouquetInputCallback(self, bouquet):
		if bouquet is not None:
			self.csel.addBouquet(bouquet, None)
		self.close()

	def keyAddBouquet(self):
		self.bouquetInputFunction()

	def showSubBouquetInputBox(self):
		self.session.openWithCallback(self.subBouquetInputCallback, VirtualKeyboard, title=_("Please enter a name for the new sub-bouquet"), text="bouquetname", maxSize=False, visibleWidth=56, type=Input.TEXT)

	def subBouquetInputCallback(self, bouquet):
		if bouquet:
			self.csel.addSubBouquet(bouquet)
		self.close()

	def moveBouquetSelected(self):
		current = self.csel.getCurrentSelection()
		blocked = self.csel.getSubBouquetFilenames(current) | {self.csel.getBouquetFilename(current), self.csel.getBouquetFilename(self.csel.getRoot())}
		bouquets = [x for x in (self.csel.getBouquetList(recursive=True, includeRoot=True) or []) if self.csel.getBouquetFilename(x[1]) not in blocked]
		if bouquets:
			self.bsel = self.session.openWithCallback(self.bouquetSelClosed, BouquetSelector, bouquets, self.moveBouquetCallback)
		else:
			self.close()

	def moveBouquetCallback(self, destination):
		if destination:
			self.csel.moveBouquet(self.csel.getCurrentSelection(), destination)
		if self.bsel is not None:
			self.bsel.close(True)
		else:
			self.close()

	def addParentalProtection(self, service):
		parentalControl.protectService(service.toCompareString())
		if config.ParentalControl.hideBlacklist.value and not parentalControl.sessionPinCached:
			self.csel.servicelist.resetRoot()
		self.close()

	def removeParentalProtection(self, service):
		self.session.openWithCallback(boundFunction(self.pinEntered, service.toCompareString()), PinInput, pinList=[config.ParentalControl.servicepin[0].value], triesEntry=config.ParentalControl.retries.servicepin, title=_("Enter the service pin"), windowTitle=_("Enter pin code"))

	def pinEntered(self, service, answer):
		if answer:
			parentalControl.unProtectService(service)
			self.close()
		elif answer is not None:
			self.session.openWithCallback(self.close, MessageBox, _("The PIN code entered is incorrect!"), MessageBox.TYPE_ERROR)
		else:
			self.close()

	def unhideParentalServices(self):
		if self.csel.protectContextMenu:
			self.session.openWithCallback(self.unhideParentalServicesCallback, PinInput, pinList=[config.ParentalControl.servicepin[0].value], triesEntry=config.ParentalControl.retries.servicepin, title=_("Enter the service pin"), windowTitle=_("Enter pin code"))
		else:
			self.unhideParentalServicesCallback(True)

	def unhideParentalServicesCallback(self, answer):
		if answer:
			service = self.csel.servicelist.getCurrent()
			parentalControl.setSessionPinCached()
			parentalControl.hideBlacklist()
			self.csel.servicelist.resetRoot()
			self.csel.servicelist.setCurrent(service)
			self.close()
		elif answer is not None:
			self.session.openWithCallback(self.close, MessageBox, _("The PIN code entered is incorrect!"), MessageBox.TYPE_ERROR)
		else:
			self.close()

	def showServiceInPiP(self):
		selectedService = self.csel.getCurrentSelection()
		currentRoot = self.csel.getRoot()
		if self.csel.dopipzap or not selectedService or not selectedService.valid() or not currentRoot:
			return 0
		if self.parentalControlEnabled and parentalControl.getProtectionLevel(selectedService.toCompareString()) != -1:
			return 0
		service = self.session.nav.getCurrentService()
		info = service and service.info()
		videoWidth = info.getInfo(iServiceInformation.sVideoWidth) if info else -1
		if videoWidth <= 720 or BoxInfo.getItem("model") != "blackbox7405":
			if self.session.pipshown:
				del self.session.pip
				if BoxInfo.getItem("LCDMiniTVPiP") and config.lcd.modepip.value >= 1:
					print("[ChannelSelection] LCDMiniTV disable PiP.")
					eDBoxLCD.getInstance().setLCDMode(config.lcd.modeminitv.value)
			self.session.pip = self.session.instantiateDialog(PictureInPicture)
			self.session.pip.setAnimationMode(0)
			self.session.pip.show()
			if self.session.pip.playService(selectedService):
				self.session.pipshown = True
				self.session.pip.servicePath = self.csel.servicePath[:-1] + [currentRoot, selectedService]
				if BoxInfo.getItem("LCDMiniTVPiP") and config.lcd.modepip.value >= 1:
					print("[ChannelSelection] LCDMiniTV enable PiP.")
					eDBoxLCD.getInstance().setLCDMode(config.lcd.modepip.value, True)
				self.close(True)
			else:
				self.session.pipshown = False
				del self.session.pip
				if BoxInfo.getItem("LCDMiniTV") and config.lcd.modepip.value >= 1:
					print("[ChannelSelection] LCDMiniTV disable PiP.")
					eDBoxLCD.getInstance().setLCDMode(config.lcd.modeminitv.value)
				self.session.openWithCallback(self.close, MessageBox, _("Could not open Picture in Picture"), MessageBox.TYPE_ERROR)
		else:
			self.session.open(MessageBox, _("Your %s %s does not support PiP HD") % getBoxDisplayName(), type=MessageBox.TYPE_INFO, timeout=5)

	def addServiceToBouquetSelected(self):
		bouquets = self.csel.getBouquetList(recursive=True)
		if bouquets is None:
			cnt = 0
		else:
			cnt = len(bouquets)
		if cnt > 1:  # Show bouquet list.
			self.bsel = self.session.openWithCallback(self.bouquetSelClosed, BouquetSelector, bouquets, self.addCurrentServiceToBouquet)
		elif cnt == 1:  # Add to only one existing bouquet.
			self.addCurrentServiceToBouquet(bouquets[0][1], closeBouquetSelection=False)

	def bouquetSelClosed(self, recursive):
		self.bsel = None
		if recursive:
			self.close(False)

	def removeSatelliteServices(self):
		self.csel.removeSatelliteServices()
		self.close()

	def copyCurrentToBouquetList(self):
		self.csel.copyCurrentToBouquetList()
		self.close()

	def copyCurrentToStreamRelay(self):
		self.csel.copyCurrentToStreamRelay()
		self.close()

	def showHDMIInInputBox(self):
		self.session.openWithCallback(self.hdmiInputCallback, VirtualKeyboard, title=_("Please enter a name for the HDMI-IN"), text="HDMI-IN", visibleWidth=56)

	def hdmiInputCallback(self, marker):
		if marker is not None:
			self.csel.addHDMIIn(marker)
		self.close()

	def showMarkerInputBox(self):
		self.session.openWithCallback(self.markerInputCallback, VirtualKeyboard, title=_("Please enter a name for the new marker"), text="markername", visibleWidth=56)

	def markerInputCallback(self, marker):
		if marker is not None:
			self.csel.addMarker(marker)
		self.close()

	def addCurrentServiceToBouquet(self, dest, closeBouquetSelection=True):
		self.csel.addServiceToBouquet(dest)
		if self.bsel is not None:
			self.bsel.close(True)
		else:
			self.close(closeBouquetSelection)  # Close bouquet selection.

	def renameEntry(self):
		if self.inBouquet and self.csel.servicelist.getCurrent() and self.csel.servicelist.getCurrent().valid() and not self.csel.entry_marked:
			self.csel.renameEntry()
			self.close()
		else:
			return 0

	def toggleMoveMode(self):
		if self.inBouquet and self.csel.servicelist.getCurrent() and self.csel.servicelist.getCurrent().valid():
			self.csel.toggleMoveMode()
			self.close()
		else:
			return 0

	def toggleMoveModeSelect(self):
		if self.inBouquet and self.csel.servicelist.getCurrent() and self.csel.servicelist.getCurrent().valid():
			self.csel.toggleMoveMode(True)
			self.close()
		else:
			return 0

	def bouquetMarkStart(self):
		self.csel.startMarkedEdit(EDIT_BOUQUET)
		self.close()

	def bouquetMarkEnd(self):
		self.csel.endMarkedEdit(abort=False)
		self.close()

	def bouquetMarkAbort(self):
		self.csel.endMarkedEdit(abort=True)
		self.close()

	def removeNewFoundFlag(self):
		eDVBDB.getInstance().removeFlag(self.csel.getCurrentSelection(), FLAG_SERVICE_NEW_FOUND)
		self.close()

	def removeAllNewFoundFlags(self):
		curpath = self.csel.getCurrentSelection().getPath()
		idx = curpath.find("satellitePosition == ")
		if idx != -1:
			tmp = curpath[idx + 21:]
			idx = tmp.find(")")
			if idx != -1:
				satpos = int(tmp[:idx])
				eDVBDB.getInstance().removeFlags(FLAG_SERVICE_NEW_FOUND, -1, -1, -1, satpos)
		self.close()

	def editAlternativeServices(self):
		self.csel.startMarkedEdit(EDIT_ALTERNATIVES)
		self.close()

	def showAlternativeServices(self):
		self.csel["Service"].editmode = True
		self.csel.enterPath(self.csel.getCurrentSelection())
		self.close()

	def removeAlternativeServices(self):
		self.csel.removeAlternativeServices()
		self.close()

	def addAlternativeServices(self):
		self.csel.addAlternativeServices()
		self.csel.startMarkedEdit(EDIT_ALTERNATIVES)
		self.close()

	def findCurrentlyPlayed(self):
		sel = self.csel.getCurrentSelection()
		if sel and sel.valid() and not self.csel.entry_marked:
			currentPlayingService = (hasattr(self.csel, "dopipzap") and self.csel.dopipzap) and self.session.pip.getCurrentService() or self.session.nav.getCurrentlyPlayingServiceOrGroup()
			self.csel.servicelist.setCurrent(currentPlayingService, adjust=False)
			if self.csel.getCurrentSelection() != currentPlayingService:
				self.csel.setCurrentSelection(sel)
			self.close()
		else:
			return 0

	def runPlugin(self, plugin):
		plugin(session=self.session, service=self.csel.getCurrentSelection())
		self.close()


class ChannelSelectionEPG(InfoBarButtonSetup):
	def __init__(self):
		self["key_info"] = StaticText(_("INFO"))
		self.ChoiceBoxDialog = None
		self.RemoveTimerDialog = None
		self.hotkeys = [
			("Info (EPG)", "info", "Infobar/openEventView"),
			("Info (EPG)" + " " + _("long"), "info_long", "Infobar/showEventInfoPlugins"),
			("Epg/Guide", "epg", "Infobar/EPGPressed/1"),
			("Epg/Guide" + " " + _("long"), "epg_long", "Infobar/showEventInfoPlugins")
		]
		self["channelSelectEPGActions"] = ButtonSetupActionMap(["ChannelSelectEPGActions"], dict((x[1], self.ButtonSetupGlobal) for x in self.hotkeys))
		self.currentSavedPath = []
		self.onExecBegin.append(self.clearLongKeyPressed)
		self.onExecEnd.append(self.suspendChoiceBoxDialog)
		self.onExecBegin.append(self.resumeChoiceBoxDialog)
		self["channelSelectEPGActions"] = HelpableActionMap(self, ["ChannelSelectInfoActions", "ChannelSelectEPGActions"], {
			"showEPGList": (self.showEPGList, _("Show EPG")),
			"showEventInfo": (self.showEventInfo, _("Show event details"))
		}, prio=0, description=_("Channel Selection Actions"))
		self["recordingActions"] = HelpableActionMap(self, ["InfobarInstantRecord"], {
			"ShortRecord": (self.RecordTimerQuestion, _("Add a RecordTimer")),
			"LongRecord": (self.doZapTimer, _("Add a ZapTimer for next event"))
		}, prio=-1, description=_("Channel Selection Actions"))
		self["dialogActions"] = HelpableActionMap(self, ["CancelActions"], {
			"cancel": (self.closeChoiceBoxDialog, _("Close the choice box"))
		}, prio=0, description=_("Channel Selection Actions"))
		self["dialogActions"].setEnabled(False)
		self["dialogActions"].execEnd()

	def getKeyFunctions(self, key):
		selections = getattr(config.misc.ButtonSetup, key).value.split(",")
		selected = []
		for selection in selections:
			buttonFunction = [x for x in getButtonSetupFunctions() if x[1] == selection and x[2] == "EPG"]
			if buttonFunction:
				selected.append(buttonFunction[0])
		return selected

	def RecordTimerQuestion(self):
		serviceref = ServiceReference(self.getCurrentSelection())
		refstr = ":".join(serviceref.ref.toString().split(":")[:11])
		self.epgcache = eEPGCache.getInstance()
		test = ["ITBDSECX", (refstr, 1, -1, 12 * 60)]  # Search next 12 hours.
		self.list = [] if self.epgcache is None else self.epgcache.lookupEvent(test)
		if len(self.list) < 1:
			return
		eventid = self.list[0][0]
		if len(self.list) == 1:
			eventidnext = None
		else:
			eventidnext = self.list[1][0]
		eventname = str(self.list[0][1])  # noqa F841
		if eventid is None:
			return
		menu1 = _("Record now")
		menu2 = _("Record next")
		for timer in self.session.nav.RecordTimer.timer_list:
			if timer.eit == eventid and ":".join(timer.service_ref.ref.toString().split(":")[:11]) == refstr:
				menu1 = _("Stop recording now")
			elif eventidnext is not None:
				if timer.eit == eventidnext and ":".join(timer.service_ref.ref.toString().split(":")[:11]) == refstr:
					menu2 = _("Change next timer")
		if eventidnext is not None:
			menu = [
				(menu1, "CALLFUNC", self.ChoiceBoxCB, self.doRecordCurrentTimer),
				(menu2, "CALLFUNC", self.ChoiceBoxCB, self.doRecordNextTimer)
			]
			if menu2 == _("Record next"):
				menu.append((_("Zap next"), "CALLFUNC", self.ChoiceBoxCB, self.doZapTimer))
				if not TIMERTYPE.ALWAYS_ZAP:
					menu.append((_("Zap+Record next"), "CALLFUNC", self.ChoiceBoxCB, self.doZapRecordTimer))
		else:
			menu = [(menu1, "CALLFUNC", self.ChoiceBoxCB, self.doRecordCurrentTimer)]
		self.ChoiceBoxDialog = self.session.instantiateDialog(ChoiceBox, choiceList=menu, buttonList=["red", "green", "yellow", "blue"], skinName="RecordTimerQuestion")
		self.setChoiceBoxDialogPosition()
		self.showChoiceBoxDialog()

	def ChoiceBoxCB(self, choice):
		self.closeChoiceBoxDialog()
		if choice:
			try:
				choice()
			except Exception:
				choice

	def RemoveTimerDialogCB(self, choice):
		self.closeChoiceBoxDialog()
		if choice:
			choice(self)

	def showChoiceBoxDialog(self):
		self["actions"].setEnabled(False)
		self["helpActions"].setEnabled(False)
		self["recordingActions"].setEnabled(False)
		self["channelSelectEPGActions"].setEnabled(False)
		self["channelSelectBaseActions"].setEnabled(False)
		self["dialogActions"].execBegin()
		self["dialogActions"].setEnabled(True)
		self.ChoiceBoxDialog.instantiateActionMap(True)
		self.ChoiceBoxDialog.show()

	def suspendChoiceBoxDialog(self):
		if self.ChoiceBoxDialog:
			self.ChoiceBoxDialog.instantiateActionMap(False)
			self.ChoiceBoxDialog.hide()

	def resumeChoiceBoxDialog(self):
		if self.ChoiceBoxDialog:
			self.ChoiceBoxDialog.instantiateActionMap(True)
			self.ChoiceBoxDialog.show()

	def closeChoiceBoxDialog(self, choice=None):
		self["dialogActions"].setEnabled(False)
		self["dialogActions"].execEnd()
		if self.ChoiceBoxDialog:
			self.ChoiceBoxDialog.instantiateActionMap(False)
			self.session.deleteDialog(self.ChoiceBoxDialog)
			self.ChoiceBoxDialog = None
		self["actions"].setEnabled(True)
		self["helpActions"].setEnabled(True)
		self["recordingActions"].setEnabled(True)
		self["channelSelectEPGActions"].setEnabled(True)
		self["channelSelectBaseActions"].setEnabled(True)

	def doRecordCurrentTimer(self):
		self.doInstantTimer(0, TIMERTYPE.ALWAYS_ZAP, parseCurentEvent)

	def doRecordNextTimer(self):
		self.doInstantTimer(0, TIMERTYPE.ALWAYS_ZAP, parseNextEvent, True)

	def doZapTimer(self):
		self.doInstantTimer(1, 0, parseNextEvent, True)

	def doZapRecordTimer(self):
		self.doInstantTimer(0, 1, parseNextEvent, True)

	def editTimer(self, timer):
		self.session.open(TimerEntry, timer)

	def doInstantTimer(self, zap, zaprecord, parseEvent, next=False):
		serviceref = ServiceReference(self.getCurrentSelection())
		refstr = ":".join(serviceref.ref.toString().split(":")[:11])
		self.epgcache = eEPGCache.getInstance()
		test = ["ITBDSECX", (refstr, 1, -1, 12 * 60)]  # Search next 12 hours.
		self.list = [] if self.epgcache is None else self.epgcache.lookupEvent(test)
		if self.list is None:
			return
		if not next:
			eventid = self.list[0][0]
			eventname = str(self.list[0][1])
		else:
			if len(self.list) < 2:
				return
			eventid = self.list[1][0]
			eventname = str(self.list[1][1])
		if eventid is None:
			return
		for timer in self.session.nav.RecordTimer.timer_list:
			if timer.eit == eventid and ":".join(timer.service_ref.ref.toString().split(":")[:11]) == refstr:
				rt_func = lambda ret: self.removeTimer(timer)  # noqa E731
				if not next:
					menu = [(_("Delete Timer"), "CALLFUNC", rt_func), (_("No"), "CALLFUNC", self.closeChoiceBoxDialog)]
					title = _("Do you really want to remove the timer for %s?") % eventname
				else:
					cb_func2 = lambda ret: self.editTimer(timer)  # noqa E731
					menu = [
						(_("Delete Timer"), "CALLFUNC", self.RemoveTimerDialogCB, rt_func),
						(_("Edit Timer"), "CALLFUNC", self.RemoveTimerDialogCB, cb_func2)
					]
					title = _("Select action for timer %s:") % eventname
				self.ChoiceBoxDialog = self.session.instantiateDialog(ChoiceBox, title=title, choiceList=menu, buttonList=["red", "green"], skinName="RecordTimerQuestion")
				self.setChoiceBoxDialogPosition()
				self.showChoiceBoxDialog()
				break
		else:
			newEntry = RecordTimerEntry(serviceref, checkOldTimers=True, dirname=preferredTimerPath(), *parseEvent(self.list, isZapTimer=zap))
			if not newEntry:
				return
			self.InstantRecordDialog = self.session.instantiateDialog(InstantRecordTimerEntry, newEntry, zap, zaprecord)
			retval = [True, self.InstantRecordDialog.retval()]
			self.session.deleteDialogWithCallback(self.finishedAdd, self.InstantRecordDialog, retval)

	def setChoiceBoxDialogPosition(self):
		indx = self.servicelist.getCurrentIndex()
		ipp = self.servicelist.instance.size().height() / self.servicelist.ItemHeight
		while indx + 1 > ipp:
			indx -= ipp
		sf = getSkinFactor()
		selx = min(self.servicelist.instance.size().width() + self.servicelist.instance.position().x(), 1280 * sf)
		sely = min(self.servicelist.instance.position().y() + (self.servicelist.ItemHeight * indx), 720 * sf)
		posx = max(self.instance.position().x() + selx - self.ChoiceBoxDialog.instance.size().width() - 20 * sf, 0)
		posy = self.instance.position().y() + sely
		posy += self.servicelist.ItemHeight - 2 * sf
		if posy + self.ChoiceBoxDialog.instance.size().height() > 720 * sf:
			posy -= self.servicelist.ItemHeight - 4 * sf + self.ChoiceBoxDialog.instance.size().height()
		self.ChoiceBoxDialog.instance.move(ePoint(int(posx), int(posy)))

	def finishedAdd(self, answer):
		# print("[ChannelSelection] Finished add.")
		if isinstance(answer, bool) and answer:  # Special case for close recursive.
			self.close(True)
			return
		if answer[0]:
			entry = answer[1]
			simulTimerList = self.session.nav.RecordTimer.record(entry)
			if simulTimerList is not None:
				for x in simulTimerList:
					if x.setAutoincreaseEnd(entry):
						self.session.nav.RecordTimer.timeChanged(x)
				simulTimerList = self.session.nav.RecordTimer.record(entry)
				if simulTimerList is not None:
					if not entry.repeated and not config.recording.margin_before.value and not config.recording.margin_after.value and len(simulTimerList) > 1:
						change_time = False
						conflict_begin = simulTimerList[1].begin
						conflict_end = simulTimerList[1].end
						if conflict_begin == entry.end:
							entry.end -= 30
							change_time = True
						elif entry.begin == conflict_end:
							entry.begin += 30
							change_time = True
						if change_time:
							simulTimerList = self.session.nav.RecordTimer.record(entry)
					if simulTimerList is not None:
						self.session.openWithCallback(self.finishSanityCorrection, TimerSanityConflict, simulTimerList)

	def finishSanityCorrection(self, answer):
		self.finishedAdd(answer)

	def removeTimer(self, timer):
		timer.afterEvent = AFTEREVENT.NONE
		self.session.nav.RecordTimer.removeEntry(timer)
		self.closeChoiceBoxDialog()

	def showEPGList(self):
		ref = self.getCurrentSelection()
		if ref:
			infoKey = getattr(getattr(config, "usage", None), "servicelist_infokey", None)
			infoKeyValue = getattr(infoKey, "value", "event")
			handler = getServicelistInfoKeyHandler(infoKeyValue)
			if handler is not None:
				try:
					if handler(self):
						return
				except Exception as err:
					print("[ChannelSelection] Servicelist EPG handler '%s' failed: %s" % (infoKeyValue, err))
			self.savedService = ref
			self.session.openWithCallback(self.SingleServiceEPGClosed, EPGSelection, ref, serviceChangeCB=self.changeServiceCB, EPGtype="single")

	def showEventInfo(self):
		infoKey = getattr(getattr(config, "usage", None), "servicelist_infokey", None)
		infoKeyValue = getattr(infoKey, "value", "event")
		if infoKeyValue == "epg":
			self.showEPGList()
			return
		handler = getServicelistInfoKeyHandler(infoKeyValue)
		if handler is not None:
			try:
				if handler(self):
					return
			except Exception as err:
				print("[ChannelSelection] Servicelist info-key handler '%s' failed: %s" % (infoKeyValue, err))
		self.showDefaultEventInfo()

	def showDefaultEventInfo(self):
		ref = self.getCurrentSelection()
		if ref:
			epglist = []
			epg = eEPGCache.getInstance()
			ptr = ref and ref.valid() and epg.lookupEventTime(ref, -1)
			if ptr:
				epglist.append(ptr)
				ptr = epg.lookupEventTime(ref, ptr.getBeginTime(), +1)
				if ptr:
					epglist.append(ptr)
				if epglist:
					self.epglist = epglist
					showEventViewCallback(None, self.session, False, epglist[0], ServiceReference(ref), callback=self.eventViewCallback, similarEPGCB=self.eventViewSimilarCallback)

	def eventViewCallback(self, setEvent, setService, val):
		epglist = self.epglist
		if len(epglist) > 1:
			tmp = epglist[0]
			epglist[0] = epglist[1]
			epglist[1] = tmp
			setEvent(epglist[0])

	def eventViewSimilarCallback(self, eventid, refstr):
		self.session.open(EPGSelection, refstr, None, eventid)

	def SingleServiceEPGClosed(self, ret=False):
		if ret:
			service = self.getCurrentSelection()
			if service is not None:
				self.saveChannel(service)
				self.addToHistory(service)
				self.close()
		else:
			self.setCurrentSelection(self.savedService)

	def changeServiceCB(self, direction, epg):
		beg = self.getCurrentSelection()
		while True:
			if direction > 0:
				self.moveDown()
			else:
				self.moveUp()
			cur = self.getCurrentSelection()
			if cur == beg or not (cur.flags & eServiceReference.isMarker):
				break
		epg.setService(ServiceReference(self.getCurrentSelection()))

	def zapToService(self, service, preview=False, zapback=False):
		if self.startServiceRef is None:
			self.startServiceRef = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if service is not None:
			if self.servicelist.getRoot() != self.epg_bouquet:
				self.servicelist.clearPath()
				if self.servicelist.bouquet_root != self.epg_bouquet:
					self.servicelist.enterPath(self.servicelist.bouquet_root)
				self.servicelist.enterPath(self.epg_bouquet)
			self.servicelist.setCurrent(service)
		if not zapback or preview:
			self.zap(enable_pipzap=True)
		if (self.dopipzap or zapback) and not preview:
			self.zapBack()
		if not preview:
			self.startServiceRef = None
			self.startRoot = None


class SelectionEventInfo:
	def __init__(self):
		self["Service"] = self["ServiceEvent"] = ServiceEvent()
		self["Event"] = Event()
		self.servicelist.connectSelChanged(self.__selectionChanged)
		self.timer = eTimer()
		self.timer.callback.append(self.updateEventInfo)
		self.onShown.append(self.__selectionChanged)
		self.currentBouquetPath = ""
		self.newBouquet = ""

	def __selectionChanged(self):
		if self.execing:
			self.timer.start(100, True)

	def updateBouquetPath(self, newBouquetPath):
		if self.currentBouquetPath != newBouquetPath:
			self.currentBouquetPath = newBouquetPath
			if "FROM BOUQUET" in self.currentBouquetPath:
				currentBouquet = [x for x in self.currentBouquetPath.split(";") if x]
				currentBouquet = currentBouquet[-1] if currentBouquet else ""
				serviceHandler = eServiceCenter.getInstance()
				bouquet = eServiceReference(currentBouquet)
				info = serviceHandler.info(bouquet)
				name = info and info.getName(bouquet) or ""
			elif "FROM PROVIDERS" in self.currentBouquetPath:
				name = _("Provider")
			elif "FROM SATELLITES" in self.currentBouquetPath:
				name = _("Satellites")
			elif ") ORDER BY name" in self.currentBouquetPath:
				name = _("All Services")
			else:
				name = "N/A"
			if self.newBouquet != name:
				self.newBouquet = name
				self.session.nav.currentBouquetName = name

	def updateEventInfo(self):
		cur = self.getCurrentSelection()
		service = self["Service"]
		service.newService(cur)
		self["Event"].newEvent(service.event)
		if self.newBouquet:
			service.newBouquetName(self.newBouquet)
			self.newBouquet = ""


class ChannelSelection(ChannelSelectionBase, ChannelSelectionEdit, ChannelSelectionEPG, SelectionEventInfo):
	instance = None

	def __init__(self, session):
		ChannelSelectionBase.__init__(self, session)
		if config.channelSelection.screenStyle.value:
			self.skinName = [config.channelSelection.screenStyle.value]
		elif config.usage.use_pig.value:
			self.skinName = ["ChannelSelection_PIG", "ChannelSelection"]
		elif config.usage.servicelist_mode.value == "simple":
			self.skinName = ["SlimChannelSelection", "SimpleChannelSelection", "ChannelSelection"]
		else:
			self.skinName = ["ChannelSelection"]
		self.channelListSkinNames = self.skinName
		self["DabImage"] = Pixmap()
		self["DabImage"].hide()
		self.ignoreWidgets.append("DabImage")
		self.onExecBegin.append(self.updateRadioListSkin)
		self["actions"] = HelpableActionMap(self, ["OkCancelActions", "TvRadioActions"], {
			"cancel": (self.cancel, _("Cancel service selection and exit")),
			"ok": (self.channelSelected, _("Play the selected service")),
			"keyRadio": (self.toogleTvRadio, _("Change to Radio services mode")),
			"keyTV": (self.toogleTvRadio, _("Change to TV services mode"))
		}, prio=0, description=_("Channel Selection Actions"))
		ChannelSelectionEPG.__init__(self)
		ChannelSelectionEdit.__init__(self)
		SelectionEventInfo.__init__(self)
		self.radioTV = 0
		self.__event_tracker = ServiceEventTracker(screen=self, eventmap={
			iPlayableService.evStart: self.__evServiceStart,
			iPlayableService.evEnd: self.__evServiceEnd
		})
		if not ChannelSelection.instance:  # Use only the first instance of ChannelSelection
			ChannelSelection.instance = self
		self.startServiceRef = None
		self.history_tv = []
		self.history_radio = []
		self.history = self.history_tv
		self.history_pos = 0
		self.delhistpoint = None
		self.historyZapOptions = (None, True)
		self.pipHistory = None
		if config.servicelist.startupservice.value and config.servicelist.startuproot.value:
			config.servicelist.lastmode.value = config.servicelist.startupmode.value
			if config.servicelist.lastmode.value == "tv":
				config.tv.lastservice.value = config.servicelist.startupservice.value
				config.tv.lastroot.value = config.servicelist.startuproot.value
			elif config.servicelist.lastmode.value == "radio":
				config.radio.lastservice.value = config.servicelist.startupservice.value
				config.radio.lastroot.value = config.servicelist.startuproot.value
		self.lastservice = config.tv.lastservice
		self.lastroot = config.tv.lastroot
		self.revertMode = None
		config.usage.multibouquet.addNotifier(self.multibouquet_config_changed)
		self.new_service_played = False
		self.dopipzap = False
		if config.misc.remotecontrol_text_support.value:
			self.onExecBegin.append(self.asciiOff)
		else:
			self.onExecBegin.append(self.asciiOn)
		self.mainScreenMode = None
		self.mainScreenRoot = None
		self.lastChannelRootTimer = eTimer()
		self.lastChannelRootTimer.callback.append(self.__onCreate)
		self.lastChannelRootTimer.start(100, True)
		self.pipzaptimer = eTimer()
		self.session.onShutdown.append(self.close)

	def __del__(self):
		self.session.onShutdown.remove(self.close)

	def asciiOn(self):
		rcinput = eRCInput.getInstance()
		rcinput.setKeyboardMode(rcinput.kmAscii)

	def asciiOff(self):
		rcinput = eRCInput.getInstance()
		rcinput.setKeyboardMode(rcinput.kmNone)

	def multibouquet_config_changed(self, val):
		self.getBouquetMode()

	def __evServiceStart(self):
		if self.dopipzap and hasattr(self.session, "pip"):
			self.servicelist.setPlayableIgnoreService(self.session.pip.getCurrentService() or eServiceReference())
		else:
			# self.servicelist.setPlayableIgnoreService(self.session.nav.getCurrentServiceReferenceOriginal() or eServiceReference())
			service = self.session.nav.getCurrentService()
			if service:
				info = service.info()
				if info:
					refstr = info.getInfoString(iServiceInformation.sServiceref)
					refstr, isStreamRelay = getStreamRelayRef(refstr)
					ref = eServiceReference(refstr)
					if isStreamRelay:
						if not [timer for timer in self.session.nav.RecordTimer.timer_list if timer.state == 2 and refstr == timer.service_ref]:
							ref.setAlternativeUrl(refstr, True)
					self.servicelist.setPlayableIgnoreService(ref)
		if self.execing:
			self.updateRadioListSkin()

	def __evServiceEnd(self):
		self.servicelist.setPlayableIgnoreService(eServiceReference())

	def setMode(self):
		self.rootChanged = True
		self.restoreRoot()
		lastservice = eServiceReference(self.lastservice.value)
		if lastservice.valid():
			if self.isSubservices():
				self.enterSubservices(lastservice)
			self.setCurrentSelection(lastservice)
		if self.execing:
			self.updateRadioListSkin()

	def updateRadioListSkin(self):
		if self is not ChannelSelection.instance:
			return
		skinNames = self.channelListSkinNames
		if self.mode == MODE_RADIO and config.usage.e1like_radio_mode.value:
			reference = self.session.nav.getCurrentlyPlayingServiceReference()
			if reference and reference.type == eServiceReference.idServiceDAB and findSkinScreen("ChannelSelectionRadioDABList"):
				skinNames = ["ChannelSelectionRadioDABList", *skinNames]
			elif config.skin.primary_skin.value == EMERGENCY_SKIN and findSkinScreen("ChannelSelectionRadioList"):
				skinNames = ["ChannelSelectionRadioList", *skinNames]
		if self.skinName != skinNames:
			self.skinName = skinNames
			self.reloadSkin()

	def toogleTvRadio(self):
		if self.radioTV == 1:
			self.radioTV = 0
			self.setModeTv()
		else:
			self.radioTV = 1
			self.setModeRadio()

	def setModeTv(self):
		if self.revertMode is None and config.servicelist.lastmode.value == "radio":
			self.revertMode = MODE_RADIO
		self.history = self.history_tv
		self.lastservice = config.tv.lastservice
		self.lastroot = config.tv.lastroot
		config.servicelist.lastmode.value = "tv"
		self.setTvMode()
		self.setMode()

	def setModeRadio(self, force=False):
		if self.revertMode is None and config.servicelist.lastmode.value == "tv":
			self.revertMode = MODE_TV
		if force or config.usage.e1like_radio_mode.value:
			self.history = self.history_radio
			self.lastservice = config.radio.lastservice
			self.lastroot = config.radio.lastroot
			config.servicelist.lastmode.value = "radio"
			self.setRadioMode()
			self.setMode()

	def __onCreate(self):
		if config.usage.e1like_radio_mode.value:
			if config.servicelist.lastmode.value == "tv":
				self.setModeTv()
			else:
				self.setModeRadio()
		else:
			self.setModeTv()
		lastservice = eServiceReference(self.lastservice.value)
		service = self.getCurrentSelection()
		if config.ParentalControl.servicepinactive.value:
			if not parentalControl.filesOpened:
				parentalControl.open()  # Hide the protected services. This can be the selected service as well.
			if service != lastservice and parentalControl.getProtectionLevel(lastservice.toCompareString()) != -1:
				service = lastservice  # It was already hidden, so it could not be selected.

		standbyScreen = None
		doPlay = False
		if self == ChannelSelection.instance and Screens.Standby.inStandby:  # Find Standby screen if already inStandby.
			for screen in self.session.allDialogs:
				if screen.__class__.__name__ == "Standby":
					standbyScreen = screen
					break

		if lastservice.valid():
			if standbyScreen:
				standbyScreen.prev_running_service = lastservice  # Save the last service in Standby screen.
				standbyScreen.correctChannelNumber = True
			elif self == ChannelSelection.instance:
				doPlay = True  # Do real playback only for the first instance and only if not in Standby
				startupService = self.getStartupService(lastservice)
				if startupService != lastservice:
					self.performZap(startupService)
					return

			if self.isSubservices():
				self.zap(ref=lastservice, doPlay=doPlay)
				self.enterSubservices()
			else:
				self.zap(ref=service, doPlay=doPlay)

	def getStartupService(self, service):
		# Due timers can reserve the tuners before ChannelSelection is created.
		# Keep their reservations and share a recording's transponder if the
		# requested startup service is no longer playable. Do not delay timers.
		if service.type != eServiceReference.idDVB or (service.getPath() and not service.flags & eServiceReference.isGroup):
			return service
		recordings = [timer for timer in self.session.nav.RecordTimer.timer_list
			if not timer.disabled and not timer.justplay and not timer.failed
			and timer.state in (timer.StatePrepared, timer.StateRunning) and timer.record_service]
		if recordings:
			serviceHandler = eServiceCenter.getInstance()
			ignoreService = eServiceReference()
			info = serviceHandler.info(service)
			if info and not info.isPlayable(service, ignoreService):
				for timer in recordings:
					recordingService = timer.service_ref.ref
					if recordingService.type != eServiceReference.idDVB or (recordingService.getPath() and not recordingService.flags & eServiceReference.isGroup):
						continue
					info = serviceHandler.info(recordingService)
					if info and info.isPlayable(recordingService, ignoreService):
						print(f"[ChannelSelection] Startup service '{service.toString()}' unavailable during recording, using '{recordingService.toString()}'.")
						return recordingService
		return service

	def channelSelected(self):
		ref = self.getCurrentSelection()
		try:
			doClose = not config.usage.servicelistpreview_mode.value or ref == self.session.nav.getCurrentlyPlayingServiceOrGroup()
		except Exception:
			doClose = False
		if self.startServiceRef is None and not doClose:
			self.startServiceRef = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		ref = self.getCurrentSelection()
		if self.movemode and (self.isBasePathEqual(self.bouquet_root) or self.isUserBouquetRef(ref)):
			self.toggleMoveMarked()
		elif (ref.flags & eServiceReference.flagDirectory) == eServiceReference.flagDirectory:
			if self.isSubservices(ref):
				self.enterSubservices()
			elif parentalControl.isServicePlayable(ref, boundFunction(self.bouquetParentalControlCallback, self.servicePath[:]), self.session):
				self.enterPath(ref)
				self.gotoCurrentServiceOrProvider(ref)
		elif self.bouquet_mark_edit != EDIT_OFF:
			if not (self.bouquet_mark_edit == EDIT_ALTERNATIVES and ref.flags & eServiceReference.isGroup):
				self.doMark()
		elif not (ref.flags & eServiceReference.isMarker or ref.type == -1):
			root = self.getRoot()
			if not root or not (root.flags & eServiceReference.isGroup):
				self.zap(enable_pipzap=doClose, preview_zap=not doClose)
				self.asciiOff()
				if doClose:
					if self.dopipzap:
						self.zapBack()
					self.startServiceRef = None
					self.startRoot = None
					self.correctChannelNumber()
					self.movemode and self.toggleMoveMode()
					self.editMode = False
					self.protectContextMenu = True
					self["key_green"].setText(_("Reception Lists"))
					self.close(ref)

	def bouquetParentalControlCallback(self, servicePath, ref, forceRestart=False):  # 'forceRestart' is used in ParentalControl
		self.servicePath[:] = servicePath  # The PIN check reloads the list (restoreRoot), go back to the path the bouquet was selected from.
		self.enterPath(ref)
		self.gotoCurrentServiceOrProvider(ref)

	def togglePipzap(self):
		assert self.session.pip
		title = self.instance.getTitle()
		pos = title.find(" (")
		if pos != -1:
			title = title[:pos]
		if self.dopipzap:
			# Mark PiP as inactive and effectively deactivate pipzap.
			self.hidePipzapMessage()
			self.dopipzap = False
			# Disable PiP if not playing a service.
			if self.session.pip.pipservice is None:
				self.session.pipshown = False
				del self.session.pip
			self.__evServiceStart()
			# Move to playing service.
			lastservice = eServiceReference(self.lastservice.value)
			if lastservice.valid() and self.getCurrentSelection() != lastservice:
				self.setCurrentSelection(lastservice)
			title = f"{title} {_('(TV)')}"
		else:
			# Mark PiP as active and effectively active pipzap.
			self.showPipzapMessage()
			self.dopipzap = True
			self.__evServiceStart()
			# Move to service playing in pip.
			self.setCurrentSelection(self.session.pip.getCurrentService())
			title = f"{title} {_('(PiP)')}"
		self.setTitle(title)
		# print(f"[ChannelSelection] togglePipzap DEBUG: Setting title='{self.getTitle()}'.")
		self.buildTitle()

	def showPipzapMessage(self):
		time = config.usage.infobar_timeout.index
		if time:
			self.pipzaptimer.callback.append(self.hidePipzapMessage)
			self.pipzaptimer.startLongTimer(time)
		self.session.pip.active()

	def hidePipzapMessage(self):
		if self.pipzaptimer.isActive():
			self.pipzaptimer.callback.remove(self.hidePipzapMessage)
			self.pipzaptimer.stop()
		if hasattr(self.session, "pip"):
			self.session.pip.inactive()

	def zap(self, enable_pipzap=False, preview_zap=False, checkParentalControl=True, ref=None, doPlay=True, recordingHandoff=None):
		pipHistory, self.pipHistory = self.pipHistory, None
		if recordingHandoff and not recordingHandoff.isValid():
			recordingHandoff.finish(False)
			return
		nref = ref if ref is not None else self.getCurrentSelection()
		# IPTV may have zero DVB identifiers; valid() only rejects idInvalid.
		if nref is None or not nref.valid():
			print("[ChannelSelection] Ignore zap without a valid service reference.")
			if recordingHandoff:
				recordingHandoff.finish(False)
			return
		self.curRoot = self.startRoot
		ref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if enable_pipzap and self.dopipzap:
			self.retryServicePlayTimer = None  # This request replaces a delayed one.
			ref = self.session.pip.getCurrentService()
			if ref is None or ref != nref:
				pipReference = weakrefRef(self.session.pip)

				def repeatZap(ref, forceRestart=False):
					pip = pipReference()
					if pip is not None and self.dopipzap and getattr(self.session, "pip", None) is pip:
						self.zapWithPipHistory(pipHistory, enable_pipzap=True, checkParentalControl=False, ref=ref)

				pipref = self.session.pip.resolveAlternatePipService(nref)
				if pipref and (not checkParentalControl or parentalControl.isServicePlayable(nref, repeatZap, groupService=pipref)):
					zap_res = self.session.pip.playService(pipref, checkParentalControl=False)
					if zap_res == 1:
						self.__evServiceStart()
						self.showPipzapMessage()
						self.addPipToHistory(pipHistory)
					elif zap_res == 2:
						self.retryServicePlayTimer = eTimer()
						self.retryServicePlayTimer.callback.append(boundFunction(repeatZap, pipref))
						self.retryServicePlayTimer.start(config.misc.softcam_streamrelay_delay.value, True)
				else:
					self.setStartRoot(self.curRoot)
					self.setCurrentSelection(ref)
			else:
				self.addPipToHistory(pipHistory)
		elif ref is None or ref != nref:
			if recordingHandoff:
				callback = boundFunction(self.zapCheckTimeshiftCallback, enable_pipzap, preview_zap, nref, doPlay, recordingHandoff=recordingHandoff)
				if recordingHandoff.priority:
					callback(True)
				else:
					Screens.InfoBar.InfoBar.instance.checkTimeshiftRunning(callback)
			elif not (doPlay and checkParentalControl and self.waitForPin(nref, preview_zap and self.execing, self.session.nav.getGroupService(nref))):
				Screens.InfoBar.InfoBar.instance.checkTimeshiftRunning(boundFunction(self.zapCheckTimeshiftCallback, enable_pipzap, preview_zap, nref, doPlay, checkParentalControl=checkParentalControl))
		elif not preview_zap:
			if recordingHandoff:
				recordingHandoff.finish(True)  # The target is already the live service.
			self.lastroot.value = ""  # force save root.
			self.saveRoot()
			self.saveChannel(nref)
			config.servicelist.lastmode.save()
			self.setCurrentSelection(nref)
			if self.startServiceRef is None or nref != self.startServiceRef:
				self.addToHistory(nref)
			self.rootChanged = False
			self.revertMode = None

	# Ask for the PIN before anything is changed or saved. In preview mode the PIN dialog opens on top of the
	# channel list. In all other cases it is a notification, and the list goes back to the current service.
	#
	def waitForPin(self, nref, preview_zap, groupServices):
		if parentalControl.isServicePlayable(nref, boundFunction(self.zapAfterPin, preview_zap, self.mode, self.servicePath[:]), self.session if preview_zap else None, groupServices[1]):
			return False
		if not preview_zap:
			self.restoreMode()
			self.restoreRoot()
			self.setCurrentSelection(self.session.nav.getCurrentlyPlayingServiceOrGroup() or eServiceReference(self.lastservice.value))
		return True

	def zapAfterPin(self, preview_zap, mode, servicePath, ref, forceRestart=False):  # 'forceRestart' is used in ParentalControl.
		if self.mode != mode:
			if mode == MODE_TV:
				self.setModeTv()
			else:
				self.setModeRadio(force=True)
		self.servicePath[:] = servicePath  # The PIN check reloads the list (restoreRoot), go back to the path the service was selected from.
		self.setRoot(servicePath[-1])
		self.selectAndZap(ref, preview_zap=preview_zap, checkParentalControl=False)
		if not preview_zap:
			self.startRoot = None

	def selectAndZap(self, ref, **options):
		self.setCurrentSelection(ref)
		if self.getCurrentSelection() != ref:  # A hidden service is not in the list, do not zap to the entry that is selected instead.
			options["ref"] = ref
		self.zapWithPipHistory(self.servicePath + [ref], **options)

	# Plugins replace zap(), setHistoryPath() and playService() with functions that don't know new parameters. So the
	# next three functions pass additional values as attributes, which are only valid for this call:
	# - pipHistory: This path is added to the history when the PiP plays the service.
	# - historyZapOptions: See setHistoryPath().
	# - groupServices: The service of a group (alternatives) that was checked is played, even if another one is available now.
	#
	def zapWithPipHistory(self, path, **options):
		self.pipHistory = path
		try:
			self.zap(**options)
		finally:
			self.pipHistory = None

	def zapToHistory(self, *args, oldState=None, checkParentalControl=True):
		self.historyZapOptions = (oldState, checkParentalControl)
		try:
			self.setHistoryPath(*args)
		finally:
			self.historyZapOptions = (None, True)

	def playCheckedService(self, ref, checkParentalControl, groupServices):
		self.session.nav.groupServices = groupServices
		try:
			self.session.nav.playService(ref, checkParentalControl=checkParentalControl)
		finally:
			self.session.nav.groupServices = None

	def zapCheckTimeshiftCallback(self, enable_pipzap, preview_zap, nref, doPlay, answer, recordingHandoff=None, checkParentalControl=True):
		if recordingHandoff and not recordingHandoff.isValid():
			recordingHandoff.finish(False)
			return
		if recordingHandoff and (not answer or not doPlay):
			recordingHandoff.finish(False)
			answer = False
		checkPin = answer and doPlay and checkParentalControl and not recordingHandoff
		groupServices = self.session.nav.getGroupService(nref) if checkPin else None
		if checkPin and self.waitForPin(nref, preview_zap and self.execing, groupServices):
			pass  # This can change while the time shift question is open, for example if another service of a group is going to be played now.
		elif answer:
			self.new_service_played = True
			if doPlay:
				if recordingHandoff:
					if not recordingHandoff.stopService():
						self.setStartRoot(self.curRoot)
						self.setCurrentSelection(self.session.nav.getCurrentlyPlayingServiceOrGroup())
						return
					try:
						self.session.nav.playService(nref)
					finally:
						recordingHandoff.finish(True)
				else:
					self.playCheckedService(nref, checkParentalControl, groupServices)
			if not preview_zap:
				self.lastroot.value = ""  # Force save root.
				self.saveRoot()
				self.saveChannel(nref)
				config.servicelist.lastmode.save()
				if self.startServiceRef is None or nref != self.startServiceRef:
					self.addToHistory(nref)
				if self.dopipzap and recordingHandoff is None:
					self.setCurrentSelection(self.session.pip.getCurrentService())
				else:
					self.mainScreenMode = config.servicelist.lastmode.value
					self.mainScreenRoot = self.getRoot()
				self.revertMode = None
			else:
				RemovePopup("Parental control")
				self.setCurrentSelection(nref)
		else:
			self.setStartRoot(self.curRoot)
			self.setCurrentSelection(self.session.nav.getCurrentlyPlayingServiceOrGroup())
		if not preview_zap:
			self.hide()

	def newServicePlayed(self):
		ret = self.new_service_played
		self.new_service_played = False
		return ret

	def addToHistory(self, ref):
		if self.delhistpoint is not None:
			x = self.delhistpoint
			while x <= len(self.history) - 1:
				del self.history[x]
		self.delhistpoint = None
		if self.servicePath is not None:
			tmp = self.servicePath[:]
			tmp.append(ref)
			self.history.append(tmp)
			hlen = len(self.history)
			x = 0
			while x < hlen - 1:
				if self.history[x][-1] == ref and not self.isSubservices() or self.isSubservices(self.history[x][0]):
					del self.history[x]
					hlen -= 1
				else:
					x += 1
			if hlen > HISTORY_SIZE:
				del self.history[0]
				hlen -= 1
			self.history_pos = hlen - 1

	def addPipToHistory(self, path):  # After a PIN dialog or a delay the list can already show another bouquet.
		if path:
			servicePath = self.servicePath[:]
			self.servicePath[:] = path[:-1]
			self.addToHistory(path[-1])
			self.servicePath[:] = servicePath

	def getHistoryState(self):
		return (self.history[:], self.history_pos, self.delhistpoint)

	def setHistoryState(self, state):
		self.history[:], self.history_pos, self.delhistpoint = state

	def historyBack(self):
		oldState = self.getHistoryState()
		hlen = len(self.history)
		currentPlayedRef = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if hlen > 0 and currentPlayedRef and self.history[self.history_pos][-1] != currentPlayedRef:
			self.addToHistory(currentPlayedRef)
			hlen = len(self.history)
		if hlen > 1 and self.history_pos > 0:
			self.history_pos -= 1
			self.delhistpoint = self.history_pos + 1
			self.zapToHistory(oldState=oldState)
		else:
			self.delhistpoint = self.history_pos + 1

	def historyNext(self):
		oldState = self.getHistoryState()
		self.delhistpoint = None
		hlen = len(self.history)
		if hlen > 1 and self.history_pos < hlen - 1:
			self.history_pos += 1
			self.zapToHistory(oldState=oldState)

	# Zap to the current entry of the history. If this needs the PIN, the history goes back to oldState until the PIN was entered.
	#
	def setHistoryPath(self, doZap=True):
		oldState, checkParentalControl = self.historyZapOptions
		self.historyZapOptions = (None, True)
		path = self.history[self.history_pos][:]
		ref = path.pop()
		groupServices = None
		if doZap and checkParentalControl and ref != self.session.nav.getCurrentlyPlayingServiceOrGroup():
			newState = self.getHistoryState()
			oldState = oldState or newState
			groupServices = self.session.nav.getGroupService(ref)
			if not parentalControl.isServicePlayable(ref, boundFunction(self.historyAfterPin, oldState, newState, self.mode), groupService=groupServices[1]):
				self.setHistoryState(oldState)
				return
		if self.isSubservices(path[0]):
			self.enterSubservices(ref)
		else:
			del self.servicePath[:]
			self.servicePath += path
		self.saveRoot()
		root = path[-1]
		cur_root = self.getRoot()
		if cur_root and cur_root != root:
			self.setRoot(root)
		self.servicelist.setCurrent(ref)
		if doZap:
			self.playCheckedService(ref, checkParentalControl, groupServices)
		if self.dopipzap:
			self.setCurrentSelection(self.session.pip.getCurrentService())
		else:
			self.setCurrentSelection(ref)
		self.saveChannel(ref)

	def historyAfterPin(self, oldState, newState, mode, ref, forceRestart=False):  # 'forceRestart' is used in ParentalControl.
		if self.getHistoryState() == oldState:
			self.setHistoryState(newState)
			self.zapToHistory(checkParentalControl=False)
		else:  # Another service was started while the PIN dialog was open.
			history, historyPos = newState[:2]
			self.zapAfterPin(False, mode, history[historyPos][:-1], ref)

	def historyClear(self):
		if self and self.servicelist:
			for i in list(range(0, len(self.history) - 1)):
				del self.history[0]
			self.history_pos = len(self.history) - 1
			return True
		return False

	def historyZap(self, direction):
		count = len(self.history)
		if count > 0:
			selectedItem = self.history_pos + direction
			if selectedItem < 0:
				selectedItem = 0
			elif selectedItem > count - 1:
				selectedItem = count - 1
			self.session.openWithCallback(self.historyMenuClosed, HistoryZapSelector, [x[-1] for x in self.history], markedItem=self.history_pos, selectedItem=selectedItem)

	def historyMenuClosed(self, retval):
		if not retval:
			return
		hlen = len(self.history)
		pos = 0
		for x in self.history:
			if x[-1] == retval:
				break
			pos += 1
		oldState = self.getHistoryState()
		self.delhistpoint = pos + 1
		if pos < hlen and pos != self.history_pos:
			# tmp = self.history[pos]
			# self.history.append(tmp)
			# del self.history[pos]
			self.history_pos = pos
			self.zapToHistory(oldState=oldState)

	def saveRoot(self):
		path = ""
		for i in self.servicePath:
			path += i.toString()
			path += ";"
		if path and path != self.lastroot.value:
			if self.mode == MODE_RADIO and "FROM BOUQUET \"bouquets.tv\"" in path:
				self.setModeTv()
			elif self.mode == MODE_TV and "FROM BOUQUET \"bouquets.radio\"" in path:
				self.setModeRadio()
			self.lastroot.value = path
			self.lastroot.save()
			self.updateBouquetPath(path)

	def restoreRoot(self):
		tmp = [x for x in self.lastroot.value.split(";") if x != ""]
		current = [x.toString() for x in self.servicePath]
		if tmp != current or self.rootChanged:
			self.clearPath()
			cnt = 0
			for i in tmp:
				self.servicePath.append(eServiceReference(i))
				cnt += 1
			if cnt:
				path = self.servicePath.pop()
				self.enterPath(path)
				if self.isSubservices(path):
					self.fillVirtualSubservices()
			else:
				self.showFavourites()
				self.saveRoot()
			self.rootChanged = False

	def preEnterPath(self, refstr):
		if self.servicePath and self.servicePath[0] != eServiceReference(refstr):
			pathstr = self.lastroot.value
			if pathstr is not None and refstr in pathstr:
				self.restoreRoot()
				lastservice = eServiceReference(self.lastservice.value)
				if lastservice.valid():
					self.setCurrentSelection(lastservice)
				return True
		return False

	def saveChannel(self, ref):
		if ref is not None:
			refstr = ref.toString()
		else:
			refstr = ""
		if refstr != self.lastservice.value:
			self.lastservice.value = refstr
			self.lastservice.save()

	def setCurrentServicePath(self, path, doZap=True):
		oldState = self.getHistoryState()
		if self.history:
			self.history[self.history_pos] = path
		else:
			self.history.append(path)
		self.zapToHistory(doZap, oldState=oldState)

	def getCurrentServicePath(self):
		if self.history:
			return self.history[self.history_pos]
		return None

	def recallPrevService(self):
		oldState = self.getHistoryState()
		hlen = len(self.history)
		currentPlayedRef = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if hlen > 0 and currentPlayedRef and self.history[self.history_pos][-1] != currentPlayedRef:
			self.addToHistory(currentPlayedRef)
			hlen = len(self.history)
		if hlen > 1:
			if self.isSubservices(self.history[self.history_pos][0]):  # Exit subservice!
				del self.history[self.history_pos]
				if self.history_pos > 0:
					self.history_pos -= 1
			elif self.history_pos == hlen - 1:
				tmp = self.history[self.history_pos]
				self.history[self.history_pos] = self.history[self.history_pos - 1]
				self.history[self.history_pos - 1] = tmp
			else:
				tmp = self.history[self.history_pos + 1]
				self.history[self.history_pos + 1] = self.history[self.history_pos]
				self.history[self.history_pos] = tmp
			self.zapToHistory(oldState=oldState)

	def cancel(self):
		if self.movemode:
			self.toggleMoveMode()
		if self.revertMode is None:
			self.restoreRoot()
			if self.dopipzap:
				self.setCurrentSelection(self.session.pip.getCurrentService())
			else:
				lastservice = eServiceReference(self.lastservice.value)
				if lastservice.valid() and self.getCurrentSelection() != lastservice:
					self.setCurrentSelection(lastservice)
		elif self.revertMode == MODE_TV and self.mode == MODE_RADIO:
			self.setModeTv()
		elif self.revertMode == MODE_RADIO and self.mode == MODE_TV:
			self.setModeRadio()
		self.asciiOff()
		if config.usage.servicelistpreview_mode.value:
			self.zapBack()
		self.correctChannelNumber()
		self.editMode = False
		self.protectContextMenu = True
		self["key_green"].setText(_("Reception Lists"))
		self.close(None)

	def zapBack(self):
		currentPlayedRef = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if self.startServiceRef and (currentPlayedRef is None or currentPlayedRef != self.startServiceRef):
			self.setStartRoot(self.startRoot)
			self.new_service_played = True
			self.session.nav.playService(self.startServiceRef)
			self.saveChannel(self.startServiceRef)
		else:
			self.restoreMode()
		self.startServiceRef = None
		self.startRoot = None
		if self.dopipzap:
			self.setCurrentSelection(self.session.pip.getCurrentService())
		else:
			lastservice = eServiceReference(self.lastservice.value)
			if lastservice.valid() and self.getCurrentSelection() == lastservice:
				pass  # Keep current selection.
			else:
				self.setCurrentSelection(currentPlayedRef)

	def setStartRoot(self, root):
		if root:
			if self.revertMode == MODE_TV:
				self.setModeTv()
			elif self.revertMode == MODE_RADIO:
				self.setModeRadio()
			self.revertMode = None
			self.enterUserbouquet(root)

	def restoreMode(self):
		if self.revertMode == MODE_TV:
			self.setModeTv()
		elif self.revertMode == MODE_RADIO:
			self.setModeRadio()
		self.revertMode = None

	def correctChannelNumber(self):
		current_ref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if self.dopipzap:
			tmp_mode = config.servicelist.lastmode.value
			tmp_root = self.getRoot()
			tmp_ref = self.getCurrentSelection()
			pip_ref = self.session.pip.getCurrentService()
			if tmp_ref and pip_ref and tmp_ref != pip_ref:
				self.revertMode = None
				return
			if self.mainScreenMode == "tv":
				self.setModeTv()
			elif self.mainScreenMode == "radio":
				self.setModeRadio()
			if self.mainScreenRoot:
				self.setRoot(self.mainScreenRoot)
				self.setCurrentSelection(current_ref)
		selected_ref = self.getCurrentSelection()
		if selected_ref and current_ref and selected_ref.getChannelNum() != current_ref.getChannelNum():
			oldref = self.session.nav.currentlyPlayingServiceReference
			if oldref and selected_ref == oldref or (oldref != current_ref and selected_ref == current_ref):
				self.session.nav.currentlyPlayingServiceOrGroup = selected_ref
				self.session.nav.pnav.navEvent(iPlayableService.evStart)
		if self.dopipzap:
			if tmp_mode == "tv":
				self.setModeTv()
			elif tmp_mode == "radio":
				self.setModeRadio()
			self.enterUserbouquet(tmp_root)
			title = self.instance.getTitle()
			pos = title.find(" (")
			if pos != -1:
				# title = title[:pos]
				# title += _(" (PiP)")
				self.setTitle(f"{title[:pos]} {_('(PiP)')}")
				# print(f"[ChannelSelection] correctChannelNumber DEBUG: Setting title='{self.getTitle()}'.")
				self.buildTitle()
			if tmp_ref and pip_ref and tmp_ref.getChannelNum() != pip_ref.getChannelNum():
				self.session.pip.currentService = tmp_ref
			self.setCurrentSelection(tmp_ref)
		self.revertMode = None

	def switchToAll(self, sref, recordingHandoff=None):
		if Screens.InfoBar.InfoBar.instance:
			servicelist = Screens.InfoBar.InfoBar.instance.servicelist
			if servicelist:
				isDAB = sref.type == eServiceReference.idServiceDAB
				if isDAB or (isRadioServiceReference(sref) and config.usage.e1like_radio_mode.value):
					typestr = "radio"
					if servicelist.mode != 1:
						servicelist.setModeRadio()
						servicelist.radioTV = 1
					bouquet = eServiceReference(f"{service_types_radio} ORDER BY name")
				else:
					typestr = "tv"
					if servicelist.mode != 0:
						servicelist.setModeTv()
						servicelist.radioTV = 0
					bouquet = eServiceReference(f"{service_types_tv} ORDER BY name")
				servicelist.clearPath()
				if config.usage.multibouquet.value:
					rootBouquet = eServiceReference(f"1:7:1:0:0:0:0:0:0:0:FROM BOUQUET \"bouquets.{typestr}\" ORDER BY bouquet")
					if servicelist.bouquet_root != rootBouquet:
						servicelist.bouquet_root = rootBouquet
				servicelist.enterPath(bouquet)
				options = {"recordingHandoff": recordingHandoff} if recordingHandoff else {}
				servicelist.selectAndZap(sref, enable_pipzap=recordingHandoff is None, **options)
				servicelist.correctChannelNumber()
				servicelist.startRoot = servicelist.getRoot()  # This is the previous list as long as the PIN was not entered.

	def performZap(self, sref, recordingHandoff=None):
		if recordingHandoff and not recordingHandoff.isValid():
			recordingHandoff.finish(False)
			return
		options = {"recordingHandoff": recordingHandoff} if recordingHandoff else {}

		def getBqRoot(reference):
			isTV = True
			isDAB = reference.type == eServiceReference.idServiceDAB
			if isDAB or (isRadioServiceReference(reference) and config.usage.e1like_radio_mode.value):
				isTV = False
				if config.usage.multibouquet.value:
					bqRootStr = "1:7:1:0:0:0:0:0:0:0:FROM BOUQUET \"bouquets.radio\" ORDER BY bouquet"
				else:
					return (singlebouquet_radio_ref, False)
			else:
				if config.usage.multibouquet.value:
					bqRootStr = "1:7:1:0:0:0:0:0:0:0:FROM BOUQUET \"bouquets.tv\" ORDER BY bouquet"
				else:
					return (singlebouquet_tv_ref, True)
			return (eServiceReference(bqRootStr), isTV)

		def finalZap(isTV, servicepath):
			if servicepath.endswith("current"):  # The file name of a bouquet can contain "current" as well.
				self.selectAndZap(sref, enable_pipzap=recordingHandoff is None, **options)
				return
			if isTV and self.mode != 0:
				self.setModeTv()
				self.radioTV = 0
			if not isTV and self.mode != 1:
				self.setModeRadio()
				self.radioTV = 1
			self.clearPath()
			for bouquet in servicepath.split(";"):
				if bouquet:
					self.enterPath(eServiceReference(bouquet))
			self.selectAndZap(sref, enable_pipzap=recordingHandoff is None, **options)
			self.correctChannelNumber()
			self.startRoot = self.getRoot()

		def walk(serviceHandler, bouquet, level=0):
			query = eServiceReference(bouquet)
			path = query.getPath()
			bouquetStart = path.find("FROM BOUQUET")
			if bouquetStart >= 0:  # This query also returns hidden services, see readServicesFromBouquet in ParentalControl.
				query.setPath(f"(bouquet == all) {path[bouquetStart:]}")
			servicelist = serviceHandler.list(query)
			if servicelist is not None:
				service = servicelist.getNext()
				while service.valid():
					if service.flags & eServiceReference.isDirectory:
						if level == 0 and any(name in service.getPath() for name in ('"userbouquet.LastScanned.tv"', '"userbouquet.LastScanned.radio"')):  # Don't search in LastScanned.
							service = servicelist.getNext()
							continue
						found = walk(serviceHandler, service, level + 1)
						if found:
							return f"{bouquet.toString()};{found}"
					elif service == sref:
						if bouquet != self.getRoot():
							if config.usage.multibouquet.value:
								return f"{bouquet.toString()};"
							else:
								return bouquet.toString()
						else:
							return "current"  # Fast zap if channel found in current bouquet.
					service = servicelist.getNext()
			return None

		serviceHandler = eServiceCenter.getInstance()
		bouquet, isTV = getBqRoot(sref)
		found = walk(serviceHandler, bouquet)
		if found:
			finalZap(isTV, found)
		else:
			self.switchToAll(sref, **options)


class PiPZapSelection(ChannelSelection):
	def __init__(self, session):
		ChannelSelection.__init__(self, session)
		self.skinName = ["SlimChannelSelection", "SimpleChannelSelection", "ChannelSelection"]
		self["list"] = ServiceListLegacy(self)  # Force legacy list
		self.servicelist = self["list"]
		self.startservice = None
		self.pipzapfailed = None
		if plugin_PiPServiceRelation_installed:
			self.pipServiceRelation = getRelationDict()
		else:
			self.pipServiceRelation = {}
		self.keymaptimer = eTimer()
		self.keymaptimer.callback.append(self.enableKeyMap)
		self.onShown.append(self.disableKeyMap)

	def disableKeyMap(self):
		if not hasattr(self.session, "pip"):
			if not self.pipzapfailed:
				self.startservice = self.session.nav.getCurrentlyPlayingServiceReference() or self.servicelist.getCurrent()
			else:
				self.startservice = self.startservice
			self.setCurrentSelection(self.startservice)
			self.session.pip = self.session.instantiateDialog(PictureInPicture)
			self.session.pip.show()
			self.session.pip.playService(self.startservice)
		eActionMap.getInstance().unbindNativeKey("ListboxActions", 0)
		eActionMap.getInstance().unbindNativeKey("ListboxActions", 1)
		self.keymaptimer.start(1000, True)

	def enableKeyMap(self):
		eActionMap.getInstance().bindKey("keymap.xml", "generic", 103, 5, "ListboxActions", "moveUp")
		eActionMap.getInstance().bindKey("keymap.xml", "generic", 108, 5, "ListboxActions", "moveDown")

	def channelSelected(self):
		ref = self.servicelist.getCurrent()
		if (ref.flags & eServiceReference.flagDirectory) == eServiceReference.flagDirectory:
			self.enterPath(ref)
			self.gotoCurrentServiceOrProvider(ref)
		elif not (ref.flags & eServiceReference.isMarker or ref.toString().startswith("-1")):
			root = self.getRoot()
			if not root or not (root.flags & eServiceReference.isGroup):
				n_service = self.pipServiceRelation.get(str(ref), None)
				if n_service is not None:
					newservice = eServiceReference(n_service)
				else:
					newservice = ref
				if not hasattr(self.session, "pip"):
					self.session.pip = self.session.instantiateDialog(PictureInPicture)
					self.session.pip.show()
				if self.session.pip.playService(newservice):
					self.pipzapfailed = False
					self.session.pipshown = True
					self.session.pip.servicePath = self.getCurrentServicePath()
					self.setStartRoot(self.curRoot)
					self.saveRoot()
					self.saveChannel(ref)
					self.setCurrentSelection(ref)
					if BoxInfo.getItem("LCDMiniTVPiP") and config.lcd.modepip.value >= 1:
						print("[ChannelSelection] LCDMiniTV enable PiP.")
						eDBoxLCD.getInstance().setLCDMode(config.lcd.modepip.value, True)
					self.close(True)
				else:
					self.pipzapfailed = True
					self.session.pipshown = False
					del self.session.pip
					if BoxInfo.getItem("LCDMiniTVPiP") and config.lcd.modepip.value >= 1:
						print("[ChannelSelection] LCDMiniTV disable PiP.")
						eDBoxLCD.getInstance().setLCDMode(config.lcd.modeminitv.value)
					self.close(None)

	def cancel(self):
		self.asciiOff()
		if self.startservice and hasattr(self.session, "pip") and self.session.pip.getCurrentService() and self.startservice == self.session.pip.getCurrentService():
			self.session.pipshown = False
			del self.session.pip
			if BoxInfo.getItem("LCDMiniTVPiP") and config.lcd.modepip.value >= 1:
				print("[ChannelSelection] LCDMiniTV disable PiP.")
				eDBoxLCD.getInstance().setLCDMode(config.lcd.modeminitv.value)
		self.correctChannelNumber()
		self.close(None)


class RadioInfoBar(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.setTitle(_("Radio Channel Selection"))
		# print(f"[ChannelSelection] RadioInfoBar DEBUG: Setting title='{self.getTitle()}'.")
		self["RdsDecoder"] = RdsDecoder(self.session.nav)


class ChannelSelectionRadio(ChannelSelectionBase, ChannelSelectionEdit, ChannelSelectionEPG, InfoBarBase, SelectionEventInfo):
	def __init__(self, session, infobar):
		ChannelSelectionBase.__init__(self, session)
		InfoBarBase.__init__(self)
		SelectionEventInfo.__init__(self)
		self.infobar = infobar
		self.startServiceRef = None
		self["DabImage"] = Pixmap()
		self["DabImage"].hide()
		self.ignoreWidgets.append("DabImage")
		self.onFirstExecBegin.append(self.onCreate)
		self.info = session.instantiateDialog(RadioInfoBar)  # Our simple InfoBar.
		self.info.setAnimationMode(0)
		self["actions"] = HelpableActionMap(self, ["OkCancelActions", "TvRadioActions"], {
			"ok": (self.channelSelected, _("Play the selected service")),
			"cancel": (self.cancel, _("Cancel service selection and exit")),
			"keyTV": (self.cancel, _("Cancel service selection and exit")),
			"keyRadio": (self.cancel, _("Cancel service selection and exit"))
		}, prio=0, description=_("Radio Channel Selection Actions"))
		ChannelSelectionEPG.__init__(self)
		ChannelSelectionEdit.__init__(self)
		self.__event_tracker = ServiceEventTracker(screen=self, eventmap={
			iPlayableService.evStart: self.__evServiceStart,
			iPlayableService.evEnd: self.__evServiceEnd
		})
		# RDS Radiotext / Rass Support begin.
		self.infobar = infobar  # Reference to real InfoBar (the one and only).
		self["RdsDecoder"] = self.info["RdsDecoder"]
		self["rdsActions"] = HelpableActionMap(self, ["InfobarRdsActions"], {
			"startRassInteractive": (self.startRassInteractive, _("View Rass interactive"))
		}, prio=-1, description=_("Radio Channel Selection Actions"))
		self["rdsActions"].setEnabled(False)
		infobar.rds_display.onRassInteractivePossibilityChanged.append(self.RassInteractivePossibilityChanged)
		self.onClose.append(self.__onClose)
		self.onShow.append(self.updateRadioLayout)
		self.onHide.append(self.hideRadioLayout)

	def createServiceList(self):
		return ServiceListLegacy(self)

	def getRadioSkinName(self):
		reference = self.session.nav.getCurrentlyPlayingServiceReference()
		isDAB = reference and reference.type == eServiceReference.idServiceDAB
		if isDAB and findSkinScreen("ChannelSelectionRadioDABWithEPG"):
			return "ChannelSelectionRadioDABWithEPG"
		if config.skin.primary_skin.value == EMERGENCY_SKIN:
			skinName = "ChannelSelectionRadioDAB" if isDAB else "ChannelSelectionRadioHD"
			if findSkinScreen(skinName):
				return skinName
		return "ChannelSelectionRadio"

	def reloadSkin(self):
		self.skinName = self.getRadioSkinName()
		ChannelSelectionBase.reloadSkin(self)
		if self.shown:
			self.updateRadioLayout()

	def updateRadioLayout(self):
		if not self.shown:
			return
		if self.skinName != self.getRadioSkinName():
			self.reloadSkin()
			return
		picture = self["DabImage"]
		if self.skinName in ("ChannelSelectionRadio", "ChannelSelectionRadioDABWithEPG"):
			self.info.show()
		else:
			self.info.hide()
		if picture.skinAttributes:
			self.infobar.setRadioListVisible(True, picture)
			self.infobar.dab_slide_display.slideshowChanged()
		else:
			self.infobar.rds_display.setSuppressed(True)
			self.infobar.dab_slide_display.setRadioListVisible(self.skinName != "ChannelSelectionRadio")

	def hideRadioLayout(self):
		self.info.hide()
		self.infobar.setRadioListVisible(False)

	def __onClose(self):
		del self.info["RdsDecoder"]
		self.session.deleteDialog(self.info)
		self.infobar.rds_display.onRassInteractivePossibilityChanged.remove(self.RassInteractivePossibilityChanged)
		lastservice = eServiceReference(config.tv.lastservice.value)
		self.session.nav.playService(lastservice)

	def startRassInteractive(self):
		self.infobar.dab_slide_display.rassPictureAvailable()
		self.info.hide()
		self.infobar.rass_interactive = self.session.openWithCallback(self.RassInteractiveClosed, RassInteractive)

	def RassInteractiveClosed(self):
		self.infobar.rass_interactive = None
		self.infobar.RassSlidePicChanged()

	def RassInteractivePossibilityChanged(self, state):
		self["rdsActions"].setEnabled(state)

	def cancel(self):
		self.close(None)

	def __evServiceStart(self):
		service = self.session.nav.getCurrentService()
		if service:
			info = service.info()
			if info:
				refstr = info.getInfoString(iServiceInformation.sServiceref)
				self.servicelist.setPlayableIgnoreService(eServiceReference(refstr))
		self.updateRadioLayout()

	def __evServiceEnd(self):
		self.servicelist.setPlayableIgnoreService(eServiceReference())

	def saveRoot(self):
		path = ""
		for i in self.servicePathRadio:
			path += i.toString()
			path += ";"
		if path and path != config.radio.lastroot.value:
			config.radio.lastroot.value = path
			config.radio.lastroot.save()
			self.updateBouquetPath(path)

	def restoreRoot(self):
		tmp = [x for x in config.radio.lastroot.value.split(";") if x != ""]
		current = [x.toString() for x in self.servicePath]
		if tmp != current or self.rootChanged:
			cnt = 0
			for i in tmp:
				self.servicePathRadio.append(eServiceReference(i))
				cnt += 1
			if cnt:
				path = self.servicePathRadio.pop()
				self.enterPath(path)
			else:
				self.showFavourites()
				self.saveRoot()
			self.rootChanged = False

	def preEnterPath(self, refstr):
		if self.servicePathRadio and self.servicePathRadio[0] != eServiceReference(refstr):
			pathstr = config.radio.lastroot.value
			if pathstr is not None and refstr in pathstr:
				self.restoreRoot()
				lastservice = eServiceReference(config.radio.lastservice.value)
				if lastservice.valid():
					self.setCurrentSelection(lastservice)
				return True
		return False

	def onCreate(self):
		self.setRadioMode()
		self.restoreRoot()
		currentservice = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if isRadioServiceReference(currentservice):
			lastservice = currentservice
			config.radio.lastservice.value = lastservice.toString()
			config.radio.lastservice.save()
		else:
			lastservice = eServiceReference(config.radio.lastservice.value)
		if lastservice.valid():
			self.servicelist.setCurrent(lastservice)
			self.session.nav.playService(lastservice)
		else:
			self.session.nav.stopService()

	def channelSelected(self, doClose=False):  # Just return selected service.
		ref = self.getCurrentSelection()
		if self.movemode:
			self.toggleMoveMarked()
		elif (ref.flags & eServiceReference.flagDirectory) == eServiceReference.flagDirectory:
			self.enterPath(ref)
			self.gotoCurrentServiceOrProvider(ref)
		elif self.bouquet_mark_edit != EDIT_OFF:
			if not (self.bouquet_mark_edit == EDIT_ALTERNATIVES and ref.flags & eServiceReference.isGroup):
				self.doMark()
		elif not (ref.flags & eServiceReference.isMarker):  # No marker.
			cur_root = self.getRoot()
			if not cur_root or not (cur_root.flags & eServiceReference.isGroup):
				playingref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
				if playingref is None or playingref != ref:
					self.session.nav.playService(ref)
					config.radio.lastservice.value = ref.toString()
					config.radio.lastservice.save()
				self.saveRoot()

	def zapBack(self):
		self.channelSelected()


class SimpleChannelSelection(ChannelSelectionBase):
	def __init__(self, session, title, currentBouquet=False):
		ChannelSelectionBase.__init__(self, session)
		self["list"] = ServiceListLegacy(self)  # Force legacy list
		self.servicelist = self["list"]
		self["actions"] = HelpableActionMap(self, ["OkCancelActions", "TvRadioActions"], {
			"ok": (self.channelSelected, _("Play the selected service")),
			"cancel": (self.close, _("Cancel the selection and exit")),
			"keyTV": (self.setModeTv, _("Switch to TV mode")),
			"keyRadio": (self.setModeRadio, _("Switch to Radio mode"))
		}, prio=0, description=_("Channel Selection Actions"))
		self.bouquet_mark_edit = EDIT_OFF
		self.title = title
		self.currentBouquet = currentBouquet
		self.onLayoutFinish.append(self.layoutFinished)

	def layoutFinished(self):
		self.setModeTv()
		if self.currentBouquet:
			ref = Screens.InfoBar.InfoBar.instance.servicelist.getRoot()
			if ref:
				self.enterPath(ref)
				self.gotoCurrentServiceOrProvider(ref)

	def saveRoot(self):
		pass

	def keyRecord(self):
		return 0

	def channelSelected(self):  # Just return selected service.
		ref = self.getCurrentSelection()
		if (ref.flags & eServiceReference.flagDirectory) == eServiceReference.flagDirectory:
			self.enterPath(ref)
			self.gotoCurrentServiceOrProvider(ref)
		elif not (ref.flags & eServiceReference.isMarker):
			ref = self.getCurrentSelection()
			self.close(ref)

	def setModeTv(self):
		self.setTvMode()
		self.showFavourites()

	def setModeRadio(self):
		self.setRadioMode()
		self.showFavourites()


class BouquetSelector(Screen):
	def __init__(self, session, bouquets, selectedFunc, enableWrapAround=None):
		Screen.__init__(self, session, enableHelp=True)
		self.setTitle(_("Bouquet Selector"))
		self["key_red"] = StaticText(_("Cancel"))
		self["key_green"] = StaticText(_("Select"))
		self["menu"] = MenuList([(x[0], x[1]) for x in bouquets])
		self.selectedFunc = selectedFunc
		self["actions"] = HelpableActionMap(self, ["SelectCancelActions"], {
			"cancel": (self.keyCancel, _("Cancel the bouquet selection")),
			"select": (self.keySelect, _("Select the currently highlighted bouquet"))
		}, prio=0, description=_("Bouquet Selector Actions"))
		self["navigationActions"] = HelpableActionMap(self, ["NavigationActions"], {
			"top": (self["menu"].goTop, _("Move to the first line / screen")),
			"pageUp": (self["menu"].goPageUp, _("Move up a screen")),
			"up": (self["menu"].goLineUp, _("Move up a line")),
			"down": (self["menu"].goLineDown, _("Move down a line")),
			"pageDown": (self["menu"].goPageDown, _("Move down a screen")),
			"bottom": (self["menu"].goBottom, _("Move to the last line / screen"))
		}, prio=0, description=_("Bouquet Selector Navigation Actions"))
		self.onLayoutFinish.append(self.layoutFinished)

	def layoutFinished(self):
		self["menu"].enableAutoNavigation(False)

	def keyCancel(self):
		self.close(False)

	def keySelect(self):
		current = self["menu"].getCurrent()
		self.selectedFunc(current and current[1])


class EPGBouquetSelector(BouquetSelector):
	def __init__(self, session, bouquets, selectedFunc, enableWrapAround=None):
		BouquetSelector.__init__(self, session, bouquets, selectedFunc)
		self.skinName = ["EPGBouquetSelector", "BouquetSelector"]
		self.bouquets = bouquets

	def keySelect(self):
		current = self["menu"].getCurrent()
		self.selectedFunc(current and current[1], self.bouquets)


class EpgBouquetSelector(EPGBouquetSelector):
	pass


class HistoryZapSelector(Screen):
	# HISTORY_SPACER = 0
	# HISTORY_MARKER = 1
	# HISTORY_SERVICE_NAME = 2
	# HISTORY_EVENT_NAME = 3
	# HISTORY_EVENT_DESCRIPTION = 4
	# HISTORY_EVENT_DURATION = 5
	# HISTORY_SERVICE_PICON = 6
	HISTORY_SERVICE_REFERENCE = 7

	def __init__(self, session, serviceReferences, markedItem=0, selectedItem=0):
		Screen.__init__(self, session, enableHelp=True)
		self.skinName = ["HistoryZap", "HistoryZapSelector"]
		self.setTitle(_("History Zap"))
		serviceHandler = eServiceCenter.getInstance()
		historyList = []
		for index, serviceReference in enumerate(serviceReferences):
			info = serviceHandler.info(serviceReference)
			if info:
				serviceName = info.getName(serviceReference) or ""
				eventName = ""
				eventDescription = ""
				eventDuration = ""
				event = info.getEvent(serviceReference)
				if event:
					eventName = event.getEventName() or ""
					eventDescription = event.getShortDescription()
					if not eventDescription:
						eventDescription = event.getExtendedDescription() or ""
					begin = event.getBeginTime()
					if begin:
						end = begin + event.getDuration()
						remaining = (end - int(time())) // 60
						prefix = "+" if remaining > 0 else ""
						localBegin = localtime(begin)
						localEnd = localtime(end)
						eventDuration = f"{strftime(config.usage.time.short.value, localBegin)}  -  {strftime(config.usage.time.short.value, localEnd)}    ({prefix}{ngettext('%d Min', '%d Mins', remaining) % remaining})"
				servicePicon = getChannelSelectionPiconName(str(ServiceReference(serviceReference)))
				servicePicon = loadPNG(servicePicon) if servicePicon else ""
				historyList.append(("", index == markedItem and "\u00BB" or "", serviceName, eventName, eventDescription, eventDuration, servicePicon, serviceReference))
		if config.usage.zapHistorySort.value == 0:
			historyList.reverse()
			self.selectedItem = len(historyList) - selectedItem - 1
		else:
			self.selectedItem = selectedItem
		self["key_red"] = StaticText(_("Cancel"))
		self["key_green"] = StaticText(_("Select"))
		indexNames = {
			# "Spacer": 0,  # This is a legacy value that is not actively used.  This index can be reassigned to something more useful.
			"ServiceMarker": 1,
			"ServiceName": 2,
			"EventName": 3,
			"EventDescription": 4,
			"EventDuration": 5,
			"ServicePicon": 6,
			# "ServiceReference": 7  # This is for internal use only.
		}
		self["menu"] = List(historyList, indexNames=indexNames)
		self["actions"] = HelpableActionMap(self, ["SelectCancelActions"], {
			"select": (self.keySelect, _("Select the currently highlighted service")),
			"cancel": (self.keyCancel, _("Cancel the service history zap"))
		}, prio=0, description=_("History Zap Actions"))
		previousNext = ("previous", "next") if config.usage.zapHistorySort.value else ("next", "previous")
		self["navigationActions"] = HelpableActionMap(self, ["NavigationActions", "PreviousNextActions"], {
			"top": (self["menu"].goTop, _("Move to the first line / screen")),
			"pageUp": (self["menu"].goPageUp, _("Move up a screen")),
			"up": (self["menu"].goLineUp, _("Move up a line")),
			previousNext[0]: (self["menu"].goLineUp, _("Move up a line")),
			previousNext[1]: (self["menu"].goLineDown, _("Move down a line")),
			"down": (self["menu"].goLineDown, _("Move down a line")),
			"pageDown": (self["menu"].goPageDown, _("Move down a screen")),
			"bottom": (self["menu"].goBottom, _("Move to the last line / screen"))
		}, prio=0, description=_("History Zap Navigation Actions"))
		self.onLayoutFinish.append(self.layoutFinished)

	def layoutFinished(self):
		self["menu"].enableAutoNavigation(False)
		self["menu"].setIndex(self.selectedItem)

	def keyCancel(self):
		self.close(None)  # Send None to tell the calling code that the selection was canceled.

	def keySelect(self):
		current = self["menu"].getCurrent()
		self.close(current and current[self.HISTORY_SERVICE_REFERENCE])  # Send the selected ServiceReference to the calling code.

# JB there is a setting in pli
# <item level="1" text="Multi-EPG bouquet selection" description="Enable bouquet selection in multi-EPG">config.usage.multiepg_ask_bouquet</item>
# we do not have that and we may should think about to get this


class SilentBouquetSelector:  # IanSav: Where is this used?  It is imported into InfoBarGenerics but does not appear to be used!
	def __init__(self, bouquets, enableWrapAround=False, current=0):
		self.bouquets = [x[1] for x in bouquets]
		self.pos = current
		self.enableWrapAround = enableWrapAround
		self.count = len(bouquets)

	def up(self):
		if self.pos > 0 or self.enableWrapAround:
			self.pos = (self.pos - 1) % self.count

	def down(self):
		if self.pos < (self.count - 1) or self.enableWrapAround:
			self.pos = (self.pos + 1) % self.count

	def getCurrent(self):
		return self.bouquets[self.pos]


class ChannelSelectionSetup(Setup):
	def __init__(self, session):
		Setup.__init__(self, session=session, setup="ChannelSelection")
		self.addSaveNotifier(self.onUpdateSettings)
		self.onClose.append(self.clearSaveNotifiers)

	def onUpdateSettings(self):
		ChannelSelectionSetup.updateSettings(self.session)

	@staticmethod
	def updateSettings(session, force=False):
		styleChanged = False
		styleScreenChanged = force or config.channelSelection.screenStyle.isChanged() or config.channelSelection.widgetStyle.isChanged()
		if not styleScreenChanged:
			for setting in ("showNumber", "showPicon", "showServiceTypeIcon", "showCryptoIcon", "recordIndicatorMode", "piconRatio"):
				if getattr(config.channelSelection, setting).isChanged():
					styleChanged = True
					break
			if styleChanged:
				from Screens.InfoBar import InfoBar
				InfoBarInstance = InfoBar.instance
				if InfoBarInstance is not None and InfoBarInstance.servicelist is not None:
					InfoBarInstance.servicelist.servicelist.readTemplate(config.channelSelection.widgetStyle.value)
		else:
			InfoBarInstance = Screens.InfoBar.InfoBar.instance
			if InfoBarInstance is not None and InfoBarInstance.servicelist is not None:
				oldDialogIndex = (-1, None)
				oldSummarys = InfoBarInstance.servicelist.summaries[:]
				for index, dialog in enumerate(session.dialog_stack):
					if isinstance(dialog[0], ChannelSelection):
						oldDialogIndex = (index, dialog[1])
				oldServiceList = InfoBarInstance.servicelist
				lastSettings = (config.servicelist.lastmode, config.tv.lastservice, config.tv.lastroot, config.radio.lastservice, config.radio.lastroot)
				lastValues = [x.value for x in lastSettings]
				ChannelSelection.instance = None
				InfoBarInstance.servicelist = session.instantiateDialog(ChannelSelection)
				for setting, value in zip(lastSettings, lastValues):  # Undo the startup service override, keep the running service.
					setting.value = value
				InfoBarInstance.servicelist.history_tv = oldServiceList.history_tv
				InfoBarInstance.servicelist.history_radio = oldServiceList.history_radio
				InfoBarInstance.servicelist.history = InfoBarInstance.servicelist.history_radio if oldServiceList.history is oldServiceList.history_radio else InfoBarInstance.servicelist.history_tv
				InfoBarInstance.servicelist.history_pos = oldServiceList.history_pos
				InfoBarInstance.connectRadioOverlays()
				InfoBarInstance.servicelist.summaries = oldSummarys
				InfoBarInstance.servicelist.isTmp = False
				InfoBarInstance.servicelist.callback = None
				if oldDialogIndex[0] != -1:
					session.dialog_stack[oldDialogIndex[0]] = (InfoBarInstance.servicelist, oldDialogIndex[1])
