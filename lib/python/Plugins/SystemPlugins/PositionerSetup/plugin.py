from time import time

from Components.NimManager import nimmanager
from Plugins.Plugin import PluginDescriptor
from Screens.MessageBox import MessageBox


def getUsableRotorNims(onlyFirst=False):
	usableNims = []
	for slot in nimmanager.getNimListOfType("DVB-S"):
		if not nimmanager.nim_slots[slot].isFBCLink() and nimmanager.getRotorSatListForNim(slot, onlyFirst=onlyFirst):
			usableNims.append(slot)
			if onlyFirst:
				break
	return usableNims


def PositionerMain(session, **kwargs):
	messageText = ""
	if session.nav.isCurrentServiceStreamRelay:
		messageText = _("Stream Relay is active, please switch to a none Stream Relay channel.")
	else:
		if not nimmanager.getNimListOfType("DVB-S"):
			messageText = _("No positioner capable frontend found.")
		else:
			nextRecording = session.nav.RecordTimer.getNextRecordingTime()
			secondsUntilRecording = nextRecording - time() if nextRecording and nextRecording > 0 else -1
			if session.nav.getAnyRecordingsCount() or 0 <= secondsUntilRecording < 360:
				messageText = _("A recording is running or will start within six minutes. Please try the positioner setup later.")
			else:
				from .ui import PositionerSetup, RotorNimSelection  # Only load the screens when they are needed.
				usableNims = getUsableRotorNims()
				if len(usableNims) == 1:
					session.open(PositionerSetup, usableNims[0])
				elif len(usableNims) > 1:
					session.open(RotorNimSelection, usableNims)
				else:
					messageText = _("No tuner is configured for use with a DiSEqC positioner!")
	if messageText:
		session.open(MessageBox, messageText, MessageBox.TYPE_ERROR, timeout=5)


def PositionerSetupStart(menuid, **kwargs):
	if menuid == "scan" and getUsableRotorNims(onlyFirst=True):
		return [(_("Positioner setup"), PositionerMain, "positioner_setup", None)]
	return []


def Plugins(**kwargs):
	if nimmanager.hasNimType("DVB-S"):
		return PluginDescriptor(name=_("Positioner setup"), description=_("Setup your positioner"), where=PluginDescriptor.WHERE_MENU, needsRestart=False, fnc=PositionerSetupStart)
	else:
		return []
