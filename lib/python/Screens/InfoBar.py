# flake8: noqa E402

from glob import glob
from os.path import normpath, splitext

from enigma import eProfileWrite

from skin import EMERGENCY_SKIN, findSkinScreen

# workaround for required config entry dependencies.
import Screens.MovieSelection
from Components.Label import Label
from Components.MovieInformation import MovieInformation
from Components.MovieListStyle import movieListStyles
from Components.Pixmap import MultiPixmap
from Components.PluginComponent import plugins
from Components.SystemInfo import BoxInfo, getBoxDisplayName  # noqa F401
from Plugins.Plugin import PluginDescriptor
from Screens.ButtonSetup import InfoBarButtonSetup
from Screens.MessageBox import MessageBox
from Screens.MovieLibrary import MovieLibraryView
from Screens.MovieSelectionActions import MoviePlayerFileActions
from Screens.Screen import Screen
from Tools.Directories import fileExists
from Tools.MoviePlaylist import moviePlayQueue

import enigma
eProfileWrite("LOAD:enigma")


eProfileWrite("LOAD:InfoBarGenerics")
from Screens.InfoBarGenerics import InfoBarShowHide, \
	InfoBarNumberZap, InfoBarChannelSelection, InfoBarMenu, InfoBarRdsDecoder, InfoBarRedButton, InfoBarVmodeButton, \
	InfoBarEPG, InfoBarSeek, InfoBarInstantRecord, InfoBarResolutionSelection, InfoBarAspectSelection, \
	InfoBarAudioSelection, InfoBarAdditionalInfo, InfoBarNotifications, InfoBarDish, InfoBarUnhandledKey, InfoBarLongKeyDetection, \
	InfoBarSubserviceSelection, InfoBarShowMovies, \
	InfoBarServiceNotifications, InfoBarPVRState, InfoBarCueSheetSupport, InfoBarSimpleEventView, InfoBarBuffer, \
	InfoBarSummarySupport, InfoBarMoviePlayerSummarySupport, InfoBarTimeshiftState, InfoBarTeletextPlugin, InfoBarExtensions, \
	InfoBarSubtitleSupport, InfoBarPiP, InfoBarPlugins, InfoBarServiceErrorPopupSupport, InfoBarJobman, InfoBarZoom, InfoBarSleepTimer, InfoBarOpenOnTopHelper, InfoBarHandleBsod, \
	InfoBarHdmi, setResumePoint, setResumePointWatched

eProfileWrite("LOAD:InitBar_Components")
from Components.ActionMap import HelpableActionMap
from Components.Timeshift import InfoBarTimeshift
from Components.config import config
from Components.ServiceEventTracker import ServiceEventTracker, InfoBarBase

eProfileWrite("LOAD:InfoBar_Class")


class InfoBar(InfoBarBase, InfoBarShowHide,
	InfoBarNumberZap, InfoBarChannelSelection, InfoBarMenu, InfoBarEPG, InfoBarRdsDecoder,
	InfoBarInstantRecord, InfoBarAudioSelection, InfoBarRedButton, InfoBarResolutionSelection, InfoBarAspectSelection, InfoBarVmodeButton,
	InfoBarAdditionalInfo, InfoBarNotifications, InfoBarDish, InfoBarUnhandledKey, InfoBarLongKeyDetection,
	InfoBarSubserviceSelection, InfoBarTimeshift, InfoBarSeek, InfoBarCueSheetSupport, InfoBarBuffer,
	InfoBarSummarySupport, InfoBarTimeshiftState, InfoBarTeletextPlugin, InfoBarExtensions,
	InfoBarPiP, InfoBarPlugins, InfoBarSubtitleSupport, InfoBarServiceErrorPopupSupport, InfoBarJobman, InfoBarZoom, InfoBarSleepTimer, InfoBarOpenOnTopHelper, InfoBarHandleBsod,
	InfoBarHdmi, InfoBarButtonSetup, Screen):

	instance = None

	def __init__(self, session):
		Screen.__init__(self, session, enableHelp=True)
		self.showInfoBarLite = config.usage.show_infobar_lite.value
		if self.showInfoBarLite:
			self.skinName = ["InfoBarLite", "InfoBar"]
		self.onExecBegin.append(self.updateInfoBarSkin)

		self["actions"] = HelpableActionMap(self, "InfobarActions", {
			"showMovies": (self.showMovies, _("Open Movie Selection")),  # PLAY, VIDEO (Break), PVR (Break), FILE (Break), MEDIA (Break).
			"showRadio": (self.showRadioButton, _("Open Radio bouquet selection")),  # RADIO (Break).
			"showTv": (self.showTvButton, _("Open TV bouquet selection")),  # TV (Break).
			"toogleTvRadio": (self.toogleTvRadio, _("Toggles between TV and Radio")),  # Not defined in keymap!
			"openBouquetList": (self.openBouquetList, _("Open Bouquet selection")),  # TV (Long), RADIO (Long), FAV (Break). AB (Break).
			"showMediaPlayer": (self.showMediaPlayer, _("Open Media Player")),  # VIDEO (Long), PVR (Long), LIST (Break).
			"openTimerList": (self.openTimerList, _("Open RecordTimer Overview")),  # PROGRAM (Break), SLOW (Break), F5 (Break), TIME (Break).
			"openAutoTimerList": (self.openAutoTimerList, _("Open AutoTimer Overview")),  # PROGRAM (Long), CALENDAR (Break).
			"openEPGSearch": (self.openEPGSearch, _("Open EPGSearch")),  # SEARCH (Break).
			"openIMDB": (self.openIMDB, _("Open IMDb")),  # SEARCH (Long).
			"showMC": (self.showMediaCenter, _("Open MediaCenter")),  # Not defined in keymap!
			"openSleepTimer": (self.openSleepTimer, _("Open SleepTimer Settings")),  # SLEEP (Break).
			"openSchedulerList": (self.openSchedulerList, _("Open Scheduler Overview")),  # SLEEP (Long).
			"ZoomInOut": (self.ZoomInOut, _("Zoom In/Out TV")),  # ZOOM (Break).
			"ZoomOff": (self.ZoomOff, _("Zoom Off")),  # ZOOM (Long).
			"showWWW": (self.showPORTAL, _("Open MediaStream")),  # WWW (Break), F1 (Break), F2 (Break).
			"showSetup": (self.showSetup, _("Open Setup menu")),  # SETUP.
			"showInformation": (self.showInformation, _("Open Information menu")),  # QUESTION.
			"showFormat": (self.showFormat, _("Open VideoMode")),  # Not defined in keymap!
			"showPluginBrowser": (self.showPluginBrowser, _("Open Plugin Browser")),  # DIRECTORY (Break).
			"showBoxPortal": (self.showBoxPortal, _("Open Box Portal")),  # F6 (Break).
			"openSimpleUnmount": (self.openSimpleUnmount, _("Open Simple Umount")),  # EJECT (Break).
			}, prio=2, description=_("Live TV Actions"))

		self["key_red"] = Label()
		self["key_yellow"] = Label()
		self["key_blue"] = Label()
		self["key_green"] = Label()
		self.allowPiP = True
		self.radioTV = 0
		for x in InfoBarBase, InfoBarShowHide, \
				InfoBarNumberZap, InfoBarChannelSelection, InfoBarMenu, InfoBarEPG, InfoBarRdsDecoder, \
				InfoBarInstantRecord, InfoBarAudioSelection, InfoBarRedButton, InfoBarUnhandledKey, InfoBarLongKeyDetection, InfoBarResolutionSelection, InfoBarVmodeButton, \
				InfoBarAdditionalInfo, InfoBarNotifications, InfoBarDish, InfoBarSubserviceSelection, InfoBarAspectSelection, InfoBarBuffer, \
				InfoBarTimeshift, InfoBarSeek, InfoBarCueSheetSupport, InfoBarSummarySupport, InfoBarTimeshiftState, \
				InfoBarTeletextPlugin, InfoBarExtensions, InfoBarPiP, InfoBarSubtitleSupport, InfoBarJobman, InfoBarZoom, InfoBarSleepTimer, InfoBarOpenOnTopHelper, InfoBarHandleBsod, \
				InfoBarHdmi, InfoBarPlugins, InfoBarServiceErrorPopupSupport, InfoBarButtonSetup:
			x.__init__(self)
		# self.helpList.append((self["actions"], "InfobarActions", [("showMovies", _("Open Movie Selection"))]))
		# self.helpList.append((self["actions"], "InfobarActions", [("showRadio", _("Open Radio bouquet selection"))]))
		self.__event_tracker = ServiceEventTracker(screen=self, eventmap={
			enigma.iPlayableService.evStart: self.updateInfoBarSkin,
			enigma.iPlayableService.evUpdatedEventInfo: self.__eventInfoChanged,
			enigma.iPlayableService.evUpdateTags: self.__eventInfoChanged
		})
		self.current_begin_time = 0
		assert InfoBar.instance is None, "class InfoBar is a singleton class and just one instance of this class is allowed!"
		InfoBar.instance = self

		if config.usage.energyTimer.value:
			self.setEnergyTimer(config.usage.energyTimer.value, showMessage=False)

		if config.misc.initialchannelselection.value:
			self.onShown.append(self.showMenu)

		self.zoomrate = 0
		self.zoomin = 1

		self.onShow.append(self.doButtonsCheck)

	def updateInfoBarSkin(self):
		self.showInfoBarLite = config.usage.show_infobar_lite.value
		skinName = ["InfoBarLite", "InfoBar"] if self.showInfoBarLite else "InfoBar"
		reference = self.session.nav.getCurrentlyPlayingServiceReference()
		if reference and reference.type == enigma.eServiceReference.idServiceDAB and config.skin.primary_skin.value == EMERGENCY_SKIN and findSkinScreen("InfoBarDAB"):
			skinName = "InfoBarDAB"
		if self.skinName != skinName:
			self.skinName = skinName
			if self.instance is not None:
				self.reloadSkin()

	def showMenu(self):
		self.onShown.remove(self.showMenu)
		config.misc.initialchannelselection.value = False
		config.misc.initialchannelselection.save()
		self.showMainMenu()

	def doButtonsCheck(self):
		self["key_blue"].setText(_("Extensions"))

	def __onClose(self):
		InfoBar.instance = None

	def __eventInfoChanged(self):
		if self.execing:
			service = self.session.nav.getCurrentService()
			old_begin_time = self.current_begin_time
			info = service and service.info()
			ptr = info and info.getEvent(0)
			self.current_begin_time = ptr and ptr.getBeginTime() or 0
			if config.usage.show_infobar_on_event_change.value:
				if old_begin_time and old_begin_time != self.current_begin_time:
					self.doShow()

	def __checkServiceStarted(self):
		self.__serviceStarted()
		self.onExecBegin.remove(self.__checkServiceStarted)

	def serviceStarted(self):  # override from InfoBarShowHide
		new = self.servicelist.newServicePlayed()
		if self.execing:
			InfoBarShowHide.serviceStarted(self)
			self.current_begin_time = 0
		elif self.__checkServiceStarted not in self.onShown and new:
			self.onShown.append(self.__checkServiceStarted)

	def __checkServiceStarted(self):
		self.serviceStarted()
		self.onShown.remove(self.__checkServiceStarted)

	def openBouquetList(self):
		radioMode = self.servicelist.mode == self.servicelist.MODE_RADIO
		buttonMode = config.usage.tvradiobutton_mode.value
		if radioMode:
			self.showRadioChannelList(True)
		else:
			self.showTvChannelList(True)
		if buttonMode == "MovieList" and not radioMode:
			self.showMovies()
		elif buttonMode == "BouquetList":
			self.servicelist.showFavourites()

	def showTvButton(self):
		mode = BoxInfo.getItem("TVButtonMode")
		if mode & 1:
			self.toogleTvRadio()
		elif mode & 2:
			self.showMovies()
		else:
			self.showTv()

	def showTv(self):
		if config.usage.tvradiobutton_mode.value == "MovieList":
			self.showTvChannelList(True)
			self.showMovies()
		elif config.usage.tvradiobutton_mode.value == "BouquetList":
			self.showTvChannelList(True)
			if config.usage.show_servicelist.value:
				self.servicelist.showFavourites()
		else:
			self.showTvChannelList(True)

	def showRadioButton(self):
		(self.toogleTvRadio if BoxInfo.getItem("TVButtonMode") & 4 else self.showRadio)()

	def showRadio(self):
		if config.usage.e1like_radio_mode.value:
			if config.usage.tvradiobutton_mode.value == "BouquetList":
				self.showRadioChannelList(True)
				if config.usage.show_servicelist.value:
					self.servicelist.showFavourites()
			else:
				self.showRadioChannelList(True)
		else:
			from Screens.ChannelSelection import ChannelSelectionRadio  # Avoid a circular import during InfoBar initialization.
			self.session.openWithCallback(self.ChannelSelectionRadioClosed, ChannelSelectionRadio, self)

	def toogleTvRadio(self):
		if self.radioTV == 1:
			self.radioTV = 0
			self.showTv()
		else:
			self.radioTV = 1
			self.showRadio()

	def ChannelSelectionRadioClosed(self, *arg):
		self.radioTV = 0
		self.doShow()

	def showMovies(self, defaultRef=None):
		if BoxInfo.getItem("BoxPortal"):
			from Screens.BoxPortal import BoxPortal
			self.session.open(BoxPortal)
		else:
		#	self.lastservice = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		#	if self.lastservice and ':0:/' in self.lastservice.toString():
		#		self.lastservice = enigma.eServiceReference(config.movielist.curentlyplayingservice.value)
		#	self.session.openWithCallback(self.movieSelected, Screens.MovieSelection.MovieSelection, defaultRef, timeshiftEnabled = self.timeshiftEnabled())
			self.showMoviePlayer(defaultRef)

	def showMoviePlayer(self, defaultRef=None):  # for using with hotkeys (ButtonSetup.py) regardless of plugins which overwrite the showMovies function
		self.lastservice = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if self.lastservice and ':0:/' in self.lastservice.toString():
			self.lastservice = enigma.eServiceReference(config.movielist.curentlyplayingservice.value)
		self.session.openWithCallback(self.movieSelected, Screens.MovieSelection.MovieSelection, defaultRef, timeshiftEnabled=self.timeshiftEnabled())

	def movieSelected(self, service, fromMovieSelection=True):
		ref = self.lastservice
		del self.lastservice
		if service is None:
			if ref and not self.session.nav.getCurrentlyPlayingServiceOrGroup():
				self.session.nav.playService(ref)
		else:
			self.session.open(MoviePlayer, service, slist=self.servicelist, lastservice=ref, fromMovieSelection=fromMovieSelection)

	def showMediaPlayer(self):  # Used by BoxPortal.py
		try:
			from Plugins.Extensions.MediaPlayer.plugin import MediaPlayer
			self.session.open(MediaPlayer)
			# no_plugin = False
		except Exception:
			self.session.open(MessageBox, _("The MediaPlayer plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def showMediaCenter(self):
		try:
			from Plugins.Extensions.BMediaCenter.plugin import DMC_MainMenu
			self.session.open(DMC_MainMenu)
			# no_plugin = False
		except Exception:
			self.session.open(MessageBox, _("The MediaCenter plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def openSleepTimer(self):
		from Screens.SleepTimer import SleepTimerButton
		self.session.open(SleepTimerButton)

	def openTimerList(self):
		from Screens.Timers import RecordTimerOverview
		self.session.open(RecordTimerOverview)

	def openSchedulerList(self):
		from Screens.Timers import SchedulerOverview
		self.session.open(SchedulerOverview)

	@staticmethod
	def _getAutoTimerPluginFunc():
		# Use the WHERE_MENU descriptor because it's the only
		# AutoTimer plugin descriptor that opens the AutoTimer
		# overview and is always present.

		for plugin in plugins.getPlugins(PluginDescriptor.WHERE_MENU):
			if plugin.name == _("Auto Timers"):  # Must use translated name same as in the po of plugin autotimer
				menuEntry = plugin("timermenu")
				if menuEntry and len(menuEntry[0]) > 1 and callable(menuEntry[0][1]):
					return menuEntry[0][1]
		return None

	def openAutoTimerList(self):
		autotimerFunc = self._getAutoTimerPluginFunc()
		if autotimerFunc is not None:
			autotimerFunc(self.session)
		else:
			self.session.open(MessageBox, _("The AutoTimer plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def openEPGSearch(self):
		try:
			for plugin in plugins.getPlugins([PluginDescriptor.WHERE_PLUGINMENU, PluginDescriptor.WHERE_EXTENSIONSMENU, PluginDescriptor.WHERE_EVENTINFO]):
				if plugin.name == _("EPGSearch") or plugin.name == _("search EPG...") or plugin.name == "Durchsuche EPG...":
					self.runPlugin(plugin)
					break
		except Exception:
			self.session.open(MessageBox, _("The EPGSearch plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def openIMDB(self):
		try:
			for plugin in plugins.getPlugins([PluginDescriptor.WHERE_PLUGINMENU, PluginDescriptor.WHERE_EXTENSIONSMENU, PluginDescriptor.WHERE_EVENTINFO]):
				if plugin.name == _("IMDb Details"):
					self.runPlugin(plugin)
					break
		except Exception:
			self.session.open(MessageBox, _("The IMDb plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def openSimpleUnmount(self):
		try:
			for plugin in plugins.getPlugins([PluginDescriptor.WHERE_PLUGINMENU, PluginDescriptor.WHERE_EXTENSIONSMENU, PluginDescriptor.WHERE_EVENTINFO]):
				if plugin.name == _("SimpleUmount"):
					self.runPlugin(plugin)
					break
		except Exception:
			self.session.open(MessageBox, _("The SimpleUmount plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def ZoomInOut(self):
		zoomval = 0
		if self.zoomrate > 3:
			self.zoomin = 0
		elif self.zoomrate < -9:
			self.zoomin = 1
		if self.zoomin == 1:
			self.zoomrate += 1
		else:
			self.zoomrate -= 1
		if self.zoomrate < 0:
			zoomval = abs(self.zoomrate) + 10
		else:
			zoomval = self.zoomrate
		print('zoomRate:', self.zoomrate)
		print('zoomval:', zoomval)
		if fileExists("/proc/stb/vmpeg/0/zoomrate"):
			file = open('/proc/stb/vmpeg/0/zoomrate', 'w')
			file.write('%d' % int(zoomval))
			file.close()

	def ZoomOff(self):
		self.zoomrate = 0
		self.zoomin = 1
		if fileExists("/proc/stb/vmpeg/0/zoomrate"):
			file = open('/proc/stb/vmpeg/0/zoomrate', 'w')
			file.write(str(0))
			file.close()

	def showPORTAL(self):
		try:
			from Plugins.Extensions.MediaStream.plugin import MSmain as MediaStream
			MediaStream(self.session)
			# no_plugin = False
		except Exception:
			self.session.open(MessageBox, _("The MediaStream plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def showSetup(self):
		self._showMenu("setup")

	def showInformation(self):
		self._showMenu("information")

	def showFormat(self):
		try:
			from Plugins.SystemPlugins.Videomode.plugin import videoSetupMain
			self.session.instantiateDialog(videoSetupMain)
			# no_plugin = False
		except Exception:
			self.session.open(MessageBox, _("The VideoMode plugin is not installed!\nPlease install it."), type=MessageBox.TYPE_INFO, timeout=10)

	def showPluginBrowser(self):
		from Screens.PluginBrowser import PluginBrowser
		self.session.open(PluginBrowser)

	def showBoxPortal(self):
		if BoxInfo.getItem("BoxPortal"):
			from Screens.BoxPortal import BoxPortal
			self.session.open(BoxPortal)
		else:
			self.showMovies()


def setAudioTrack(service):
	try:
		from Tools.ISO639 import LanguageCodes as langC
		tracks = service and service.audioTracks()
		nTracks = tracks and tracks.getNumberOfTracks() or 0
		if not nTracks:
			return
		idx = 0
		trackList = []
		for i in list(range(nTracks)):
			audioInfo = tracks.getTrackInfo(i)
			lang = audioInfo.getLanguage()
			if lang in langC:
				lang = langC[lang][0]
			desc = audioInfo.getDescription()
			track = idx, lang, desc
			idx += 1
			trackList += [track]
		seltrack = tracks.getCurrentTrack()
		# we need default selected language from image
		# to set the audiotrack if "config.autolanguage.audio_autoselect...values" are not set
		from Components.International import international
		syslang = international.getLanguage()
		syslang = langC[syslang][0]
		if (config.autolanguage.audio_autoselect1.value or config.autolanguage.audio_autoselect2.value or config.autolanguage.audio_autoselect3.value or config.autolanguage.audio_autoselect4.value) != "---":
			audiolang = [config.autolanguage.audio_autoselect1.value, config.autolanguage.audio_autoselect2.value, config.autolanguage.audio_autoselect3.value, config.autolanguage.audio_autoselect4.value]
			caudiolang = True
		else:
			audiolang = syslang
			caudiolang = False
		# Without a match keep the track chosen by the service (saved, preferred or default track).
		useAc3 = config.autolanguage.audio_defaultac3.value
		if useAc3:
			if not tryAudioTrack(tracks, audiolang, caudiolang, trackList, seltrack, useAc3):
				tryAudioTrack(tracks, audiolang, caudiolang, trackList, seltrack, False)
		else:
			tryAudioTrack(tracks, audiolang, caudiolang, trackList, seltrack, False)
	except Exception as e:
		print("[MoviePlayer] audioTrack exception:\n" + str(e))


def tryAudioTrack(tracks, audiolang, caudiolang, trackList, seltrack, useAc3):
	for entry in audiolang:
		if caudiolang:
			# we need here more replacing for other language, or new configs with another list !!!
			# choice gives only the value, never the description
			# so we can also make some changes in "config.py" to get the description too, then we dont need replacing here !
			entry = entry.replace('eng qaa Englisch', 'English').replace('deu ger', 'German')
		for x in trackList:
			if entry == x[1] and seltrack == x[0]:
				if useAc3:
					if x[2].startswith('AC'):
						print("[MoviePlayer] audio track is current selected track: " + str(x))
						return True
				else:
					print("[MoviePlayer] audio track is current selected track: " + str(x))
					return True
			elif entry == x[1] and seltrack != x[0]:
				if useAc3:
					if x[2].startswith('AC'):
						print("[MoviePlayer] audio track match: " + str(x))
						tracks.selectTrack(x[0])
						return True
				else:
					print("[MoviePlayer] audio track match: " + str(x))
					tracks.selectTrack(x[0])
					return True
	return False


class MoviePlayer(InfoBarAspectSelection, InfoBarSimpleEventView, InfoBarBase, InfoBarShowHide, InfoBarLongKeyDetection, InfoBarMenu, InfoBarEPG,
		InfoBarSeek, InfoBarShowMovies, InfoBarInstantRecord, InfoBarAudioSelection, InfoBarResolutionSelection, InfoBarNotifications,
		InfoBarServiceNotifications, InfoBarPVRState, InfoBarCueSheetSupport,
		InfoBarMoviePlayerSummarySupport, InfoBarSubtitleSupport, Screen, InfoBarTeletextPlugin,
		InfoBarServiceErrorPopupSupport, InfoBarExtensions, InfoBarPlugins, InfoBarPiP, InfoBarZoom, InfoBarHdmi, InfoBarButtonSetup):

	ENABLE_RESUME_SUPPORT = True

	instance = None

	def __init__(self, session, service, slist=None, lastservice=None, fromMovieSelection=True):
		Screen.__init__(self, session, enableHelp=True)
		# Derived players need their own skin and plugin-specific widgets.
		if self.skinName == "MoviePlayer":
			movieListStyles.refreshChoices()
			self.skinName = movieListStyles.getProviderScreenNames([config.movielist.playerStyle.value, "MoviePlayer"] if config.movielist.playerStyle.value else ["MoviePlayer"])
		self.movieInformation = MovieInformation(self)
		self.movieFileActions = MoviePlayerFileActions(self)
		self.pts_pvrStateDialog = ""
		self.fromMovieSelection = fromMovieSelection

		self["key_yellow"] = Label()
		self["key_blue"] = Label()
		self["key_green"] = Label()

		self["eventname"] = Label()
		self["state"] = Label()
		self["speed"] = Label()
		self["statusicon"] = MultiPixmap()

		self["actions"] = HelpableActionMap(self, "MoviePlayerActions", {
			"leavePlayer": (self.leavePlayer, _("Leave movie player")),  # STOP, TV, BACK.
			"leavePlayerOnExit": (self.leavePlayerOnExit, _("Leave movie player"))  # EXIT, ESC.
		}, prio=0, description=_("Movie Player Actions"))

		self.allowPiP = True

		for x in InfoBarAspectSelection, InfoBarShowHide, InfoBarLongKeyDetection, InfoBarMenu, InfoBarEPG, \
				InfoBarBase, InfoBarSeek, InfoBarShowMovies, InfoBarInstantRecord, \
				InfoBarAudioSelection, InfoBarResolutionSelection, InfoBarNotifications, InfoBarSimpleEventView, \
				InfoBarServiceNotifications, InfoBarPVRState, InfoBarCueSheetSupport, \
				InfoBarMoviePlayerSummarySupport, InfoBarSubtitleSupport, \
				InfoBarTeletextPlugin, InfoBarServiceErrorPopupSupport, InfoBarExtensions, \
				InfoBarPlugins, InfoBarPiP, InfoBarZoom, InfoBarButtonSetup:
			x.__init__(self)

		self.onChangedEntry = []
		self.servicelist = slist
		self.lastservice = lastservice or session.nav.getCurrentlyPlayingServiceOrGroup()
		path = splitext(service.getPath())[0]
		subs = []
		for sub in ("srt", "ass", "ssa"):
			subs = glob("%s*.%s" % (path, sub))
			if subs:
				break
		if subs:
			service.setSubUri(subs[0])  # Support currently only one external sub

		session.nav.playService(service)
		self.cur_service = service
		self.returning = False
		self.onClose.append(self.__onClose)
		self.onShow.append(self.doButtonsCheck)

		self.__event_tracker = ServiceEventTracker(screen=self, eventmap={
				enigma.iPlayableService.evStart: self.__evStart
			})

		assert MoviePlayer.instance is None, "class InfoBar is a singleton class and just one instance of this class is allowed!"
		MoviePlayer.instance = self

		# is needed for every first call of MoviePlayer
		self.__evStart()

	def __evStart(self):
		serviceRef = self.session.nav.getCurrentlyPlayingServiceReference()
		service = self.session.nav.getCurrentService()
		info = service.info() if service else None
		self.movieInformation.select(serviceRef, info.getName() if info else "")
		self.switchAudioTimer = enigma.eTimer()
		self.switchAudioTimer.callback.append(self.switchAudio)
		self.switchAudioTimer.start(750, True)    # 750 is a safe-value

	def switchAudio(self):
		service = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if service:
			# we go this way for other extensions as own records(they switch over pmt)
			path = service.getPath()
			import os
			ext = os.path.splitext(path)[1].lower()
			exts = [".mkv", ".avi", ".divx", ".mp4"]      # we need more extensions here ?
			if ext.lower() in exts:
				service = self.session.nav.getCurrentService()
				if service:
					setAudioTrack(service)

	def doButtonsCheck(self):
		self["key_blue"].setText(_("Extensions"))

	def __onClose(self):
		MoviePlayer.instance = None
		if self.fromMovieSelection:
			from Screens.MovieSelection import playlist
			del playlist[:]
		Screens.InfoBar.InfoBar.instance.callServiceStarted()
		self.session.nav.playService(self.lastservice)
		if self.fromMovieSelection:
			config.usage.last_movie_played.value = self.cur_service.toString()
			config.usage.last_movie_played.save()

	def handleLeave(self, how):
		self.is_closing = True
		if self.fromMovieSelection:
			if how == "ask":
				if config.usage.setup_level.index < 2:  # -expert
					list = (
						(_("Yes"), "quit"),
						(_("No"), "continue")
					)
				else:
					list = (
						(_("Yes"), "quit"),
						(_("Yes, returning to movie list"), "movielist"),
						(_("Yes, and delete this movie"), "quitanddelete"),
						(_("Yes, delete this movie and return to movie list"), "deleteandmovielist"),
						(_("No"), "continue"),
						(_("No, but restart from begin"), "restart")
					)

				from Screens.ChoiceBox import ChoiceBox
				self.session.openWithCallback(self.leavePlayerConfirmed, ChoiceBox, title=_("Stop playing this movie?"), list=list)
			else:
				self.leavePlayerConfirmed([True, how])
		else:
			self.close()

	def leavePlayer(self):
		setResumePoint(self.session)
		self.handleLeave(config.usage.on_movie_stop.value)

	def leavePlayerOnExit(self):
		if self.shown:
			self.hide()
		elif self.session.pipshown and "popup" in config.usage.pip_hideOnExit.value:
			if config.usage.pip_hideOnExit.value == "popup":
				self.session.openWithCallback(self.hidePipOnExitCallback, MessageBox, _("Disable Picture in Picture"), simple=True)
			else:
				self.hidePipOnExitCallback(True)
		elif config.usage.leave_movieplayer_onExit.value == "popup":
			self.session.openWithCallback(self.leavePlayerOnExitCallback, MessageBox, _("Exit movie player?"), simple=True)
		elif config.usage.leave_movieplayer_onExit.value == "without popup":
			self.leavePlayerOnExitCallback(True)
		elif config.usage.leave_movieplayer_onExit.value == "stop":
			self.leavePlayer()

	def leavePlayerOnExitCallback(self, answer):
		if answer:
			setResumePoint(self.session)
			self.handleLeave("quit")

	def hidePipOnExitCallback(self, answer):
		if answer:
			self.showPiP()

	def deleteConfirmed(self, answer):
		if answer:
			self.leavePlayerConfirmed((True, "quitanddeleteconfirmed"))

	def deleteAndMovielistConfirmed(self, answer):
		if answer:
			self.leavePlayerConfirmed((True, "deleteandmovielistconfirmed"))

	def movielistAgain(self):
		if self.fromMovieSelection:
			from Screens.MovieSelection import playlist
			del playlist[:]
			self.session.nav.playService(self.lastservice)
			self.leavePlayerConfirmed((True, "movielist"))

	def leavePlayerConfirmed(self, answer):
		answer = answer and answer[1]
		if answer is None:
			return
		if answer in ("quitanddelete", "quitanddeleteconfirmed", "deleteandmovielist", "deleteandmovielistconfirmed"):
			self.movieFileActions.delete(answer)
			return

		if answer in ("quit", "quitanddeleteconfirmed"):
			self.close()
		elif answer in ("movielist", "deleteandmovielistconfirmed"):
			libraryState = MovieLibraryView.returnState
			if libraryState and libraryState[2] == self.cur_service.getPath():
				ref = self.cur_service  # Live TV may already be playing, but the library page belongs to the movie.
			elif config.movielist.stop_service.value:
				ref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
			else:
				ref = self.lastservice
			self.returning = True
			self.session.openWithCallback(self.movieSelected, Screens.MovieSelection.MovieSelection, ref)
			self.session.nav.stopService()
			if not config.movielist.stop_service.value:
				self.session.nav.playService(self.lastservice)
		elif answer == "restart":
			self.doSeek(0)
			self.setSeekState(self.SEEK_STATE_PLAY)
		elif answer in ("playlist", "playlistquit", "loop"):
			(next_service, item, length) = self.getPlaylistServiceInfo(self.cur_service)
			if next_service is not None:
				if config.usage.next_movie_msg.value:
					self.displayPlayedName(next_service, item, length)
				self.session.nav.playService(next_service, forceRestart=next_service == self.cur_service)  # A loop can return to the same movie.
				libraryState = MovieLibraryView.returnState
				if libraryState and libraryState[2] == self.cur_service.getPath() and self.session.nav.getCurrentlyPlayingServiceOrGroup() == next_service:
					MovieLibraryView.returnState = (libraryState[0], libraryState[1], next_service.getPath())  # STOP still returns to the same library page.
				self.cur_service = next_service
			else:
				if answer == "playlist":
					self.leavePlayerConfirmed([True, "movielist"])
				elif answer == "loop" and length > 0:
					self.leavePlayerConfirmed([True, "loop"])
				else:
					self.leavePlayerConfirmed([True, "quit"])
		elif answer in "repeatcurrent":
			if config.usage.next_movie_msg.value:
				(next_service, item, length) = self.getPlaylistServiceInfo(self.cur_service)
				self.displayPlayedName(self.cur_service, item, length)
			self.session.nav.stopService()
			self.session.nav.playService(self.cur_service)

	def doEofInternal(self, playing):
		if not self.execing:
			return
		if not playing:
			return
		mode = config.movielist.recordingEofAction.value
		channel = self.recordingChannel()
		seek = self.getSeek()
		length = seek.getLength() if seek else None
		position = seek.getPlayPosition() if seek else None
		caughtUp = length and position and not length[0] and not position[0] and length[1] > 0 and position[1] >= length[1] - 180000
		if channel is not None and mode != "default" and caughtUp:
			reference = self.cur_service.toString()
			if mode == "zap":
				self.recordingEofConfirmed(reference, True)
			else:
				self.session.openWithCallback(lambda answer: self.recordingEofConfirmed(reference, answer), MessageBox, _("The recording is still running. Switch to its live channel?"), type=MessageBox.TYPE_YESNO, default=True)
			return
		self.movieEof()

	def recordingChannel(self):
		path = normpath(self.cur_service.getPath()) if self.cur_service else ""
		if not path.startswith("/"):
			return None
		for timer in self.session.nav.RecordTimer.timer_list:
			if timer.isRunning() and not timer.justplay and normpath(getattr(timer, "Filename", "") or "") in (path, splitext(path)[0]):
				return timer.service_ref.ref
		return None

	def recordingEofConfirmed(self, reference, answer):
		if not self.cur_service or self.cur_service.toString() != reference:
			return
		channel = self.recordingChannel()
		if answer and channel is not None:
			self.lastservice = channel
			self.handleLeave("quit")
		else:
			self.movieEof()

	def movieEof(self):
		ref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if ref:
			setResumePointWatched(self.session, ref)
		self.handleLeave(config.usage.on_movie_eof.value)

	def up(self):
		slist = self.servicelist
		if slist and slist.dopipzap:
			if "keep" not in config.usage.servicelist_cursor_behavior.value:
				slist.moveUp()
			self.session.execDialog(slist)
		else:
			self.showMovies()

	def down(self):
		slist = self.servicelist
		if slist and slist.dopipzap:
			if "keep" not in config.usage.servicelist_cursor_behavior.value:
				slist.moveDown()
			self.session.execDialog(slist)
		else:
			self.showMovies()

	def right(self):
		# XXX: gross hack, we do not really seek if changing channel in pip :-)
		slist = self.servicelist
		if slist and slist.dopipzap:
			# XXX: We replicate InfoBarChannelSelection.zapDown here - we shouldn't do that
			if slist.inBouquet():
				prev = slist.getCurrentSelection()
				if prev:
					prev = prev.toString()
					while True:
						if config.usage.quickzap_bouquet_change.value and slist.atEnd():
							slist.nextBouquet()
						else:
							slist.moveDown()
						cur = slist.getCurrentSelection()
						if not cur or (not (cur.flags & 64)) or cur.toString() == prev:
							break
			else:
				slist.moveDown()
			slist.zap(enable_pipzap=True)
		else:
			InfoBarSeek.seekFwd(self)

	def left(self):
		slist = self.servicelist
		if slist and slist.dopipzap:
			# XXX: We replicate InfoBarChannelSelection.zapUp here - we shouldn't do that
			if slist.inBouquet():
				prev = slist.getCurrentSelection()
				if prev:
					prev = prev.toString()
					while True:
						if config.usage.quickzap_bouquet_change.value:
							if slist.atBegin():
								slist.prevBouquet()
						slist.moveUp()
						cur = slist.getCurrentSelection()
						if not cur or (not (cur.flags & 64)) or cur.toString() == prev:
							break
			else:
				slist.moveUp()
			slist.zap(enable_pipzap=True)
		else:
			InfoBarSeek.seekBack(self)

	def showMovies(self):
		if self.fromMovieSelection:
			ref = self.session.nav.getCurrentlyPlayingServiceOrGroup()
			if ref and ':0:/' not in ref.toString():
				self.playingservice = ref  # movie list may change the currently playing
			else:
				self.playingservice = enigma.eServiceReference(config.movielist.curentlyplayingservice.value)
			self.session.openWithCallback(self.movieSelected, Screens.MovieSelection.MovieSelection, ref)
		else:
			self.close()

	def movieSelected(self, service):
		if service is not None:
			self.cur_service = service
			self.is_closing = False
			self.session.nav.playService(service)
			self.returning = False
		elif self.returning:
			self.close()
		else:
			self.is_closing = False
			try:
				ref = self.playingservice
				del self.playingservice
				# no selection? Continue where we left off
				if ref and not self.session.nav.getCurrentlyPlayingServiceOrGroup():
					self.session.nav.playService(ref)
			except Exception:
				pass

	def getPlaylistServiceInfo(self, service):
		from Screens.MovieSelection import playlist
		for i, item in enumerate(playlist):
			if item == service:
				if config.usage.on_movie_eof.value == "repeatcurrent":
					return service, i + 1, len(playlist)
				indexes = list(range(i + 1, len(playlist)))
				if config.usage.on_movie_eof.value == "loop":
					indexes.extend(range(i + 1))
				index, skipped = moviePlayQueue.findPlayable(playlist, indexes)
				moviePlayQueue.showSkipped(skipped)
				if index is not None:
					return playlist[index], index + 1, len(playlist)
				break
		return None, 0, 0

	def displayPlayedName(self, ref, index, n):
		import Tools.Notifications
		# TRANSLATORS: Position in the playlist, number of entries and the movie name.
		Tools.Notifications.AddPopup(text=_("%s/%s: %s") % (index, n, self.ref2HumanName(ref)), type=MessageBox.TYPE_INFO, timeout=5)

	def ref2HumanName(self, ref):
		return enigma.eServiceCenter.getInstance().info(ref).getName(ref)
