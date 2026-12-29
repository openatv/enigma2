from glob import glob
from re import findall
from time import time

from enigma import ePythonConfigQuery, eDVBCI_UI, eDVBVolumecontrol, eServiceReference, eTimer, getApplication, iPlayableService, pNavigation

from Components.config import config, configfile
from Components.SystemInfo import ARCHITECTURE, BoxInfo
from Screens.Ci import CiHandler
from Screens.InfoBarGenerics import streamrelay
from Tools.Directories import SCOPE_CONFIG, fileReadLines, resolveFilename

MODULE_NAME = __name__.split(".")[-1]


class EarlyService:
	"""Start the last TV service before the plugins are loaded.

	The tuner and the decoder of the slow MIPS receivers then work while the
	plugins are still loading. The service stays hidden from everything else
	until ChannelSelection asks Navigation for it in the usual way. Navigation
	then takes it over and gets the events that it has missed.
	Only a plain DVB service is started early, and only if nothing else can
	need the tuner or has to decide first if and how the service is played.
	"""

	TIMER_MARGIN = 600

	def __init__(self):
		self.navigation = None
		self.reference = None
		self.events = []
		self.timer = None

	def isActive(self):
		return self.reference is not None

	def start(self):
		reference = self.getReference()
		if reference is None:
			return
		print(f"[EarlyService] Starting '{reference.toString()}'.")
		ePythonConfigQuery.setQueryFunc(configfile.getResolvedKey)
		eDVBVolumecontrol.getInstance().setVolume(0, 0)  # VolumeControl sets the saved volume.
		self.reference = reference
		self.navigation = pNavigation()
		self.navigation.m_event.get().append(self.events.append)
		self.navigation.playService(reference)

	def getReference(self):
		if not ARCHITECTURE.startswith("mips"):  # Other receivers are fast enough, the main loop would only start later.
			return None
		if not self.isNormalStart() or self.isTimerDue():
			return None
		reference = eServiceReference(config.tv.lastservice.value)
		isPlainDVB = reference.valid() and reference.type == eServiceReference.idDVB and not reference.flags and not reference.getPath()
		return reference if isPlainDVB and not streamrelay.checkService(reference) else None

	def isNormalStart(self):  # No wizard, PIN, special startup service, radio or standby.
		if config.misc.firstrun.value or config.ParentalControl.servicepinactive.value or config.servicelist.startupservice.value:
			return False
		if config.usage.e1like_radio_mode.value and config.servicelist.lastmode.value != "tv":
			return False
		if not config.usage.shutdownOK.value and config.usage.shutdownNOK_action.value != "normal":
			return False
		return config.usage.boot_action.value == "normal" and not glob(resolveFilename(SCOPE_CONFIG, "ci[0-9]*.xml"))  # A plugin loads the CI assignments.

	def isTimerDue(self):
		now = time()
		if now < 31536000:  # The clock is not set yet.
			return True
		try:
			wakeup = [int(x) for x in config.misc.nextWakeup.value.split(",")]
			if wakeup[2] > 0 and wakeup[1] - 3600 <= now <= wakeup[2] + 900:  # This can be a start for a timer, see Navigation.
				return True
		except (IndexError, ValueError):
			return True
		timers = "\n".join(fileReadLines(resolveFilename(SCOPE_CONFIG, "timers.xml"), default=[], source=MODULE_NAME))
		return any(int(begin) - self.TIMER_MARGIN < now < int(end) for begin, end in findall(r'<timer begin="(\d+)" end="(\d+)"', timers))

	def process(self):  # Let the tuner and the service go on, there is no main loop yet.
		if self.isActive():
			for _count in range(3):
				getApplication().poll(1, {})

	def getNavigation(self):
		return self.navigation or pNavigation()

	def startTimer(self):  # Do not leave the service running behind a wizard or the standby screen.
		if self.isActive():
			self.timer = eTimer()
			self.timer.callback.append(self.stop)
			self.timer.start(5000, True)

	def stop(self):
		if self.isActive():
			self.navigation.stopService()
			self.finish()
			self.showCIMenus()

	def finish(self):
		if self.timer:
			self.timer.stop()
		self.reference = None
		self.navigation.m_event.get().remove(self.events.append)
		self.navigation = None

	def takeOver(self, reference, dispatchEvent):
		"""Return True if this service is already running, stop the early service if not."""
		if not self.isActive():
			return False
		if reference is None or reference != self.reference or iPlayableService.evEnd in self.events or iPlayableService.evTuneFailed in self.events:
			self.stop()
			return False
		self.finish()
		for event in dict.fromkeys(self.events):
			dispatchEvent(event)
		self.showCIMenus()
		return True

	def showCIMenus(self):  # A module can have opened its menu before CiHandler was able to show it.
		for slot in range(BoxInfo.getItem("CommonInterface") or 0):
			if slot not in CiHandler.dlgs and eDVBCI_UI.getInstance().availableMMI(slot) == 1:
				CiHandler.ciStateChanged(slot)


earlyService = EarlyService()
