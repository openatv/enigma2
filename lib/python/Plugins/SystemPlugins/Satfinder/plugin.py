from Components.NimManager import nimmanager
from Plugins.Plugin import PluginDescriptor
from Screens.MessageBox import MessageBox


def SatfinderMain(session, close=None, **kwargs):
	nims = nimmanager.nim_slots
	nimList = []
	for n in nims:
		if not any(n.canBeCompatible(x[0]) and getattr(n.config, x[1]).configMode.value != "nothing" for x in (("DVB-S", "dvbs"), ("DVB-C", "dvbc"), ("DVB-T", "dvbt"), ("ATSC", "atsc"))):
			continue
		if n.isMultiType():
			if not (n.isCompatible("DVB-S") or n.isCompatible("DVB-T") or n.isCompatible("DVB-C") or n.isCompatible("ATSC")):
				continue
		else:
			if not (n.isCompatible("DVB-S") or n.isCompatible("DVB-T") or n.isCompatible("DVB-C") or n.isCompatible("ATSC")):
				continue
			if n.isCompatible("DVB-S") and n.config.dvbs.configMode.value in ("loopthrough", "satposdepends", "nothing"):
				continue
			if n.isCompatible("DVB-S") and len(nimmanager.getSatListForNim(n.slot)) < 1:
				continue
		nimList.append(n)

	if len(nimList) == 0:
		session.open(MessageBox, _("No satellite, terrestrial or cable tuner is configured. Please check your tuner setup."), MessageBox.TYPE_ERROR)
	else:
		from .ui import Satfinder  # Only load the screen when it is needed.
		session.openWithCallback(close, Satfinder)


def SatfinderStart(menuid, **kwargs):
	if menuid == "scan":
		return [(_("Signal Finder"), SatfinderMain, "satfinder", None)]
	else:
		return []


def Plugins(**kwargs):
	if nimmanager.hasNimType("DVB-S") or nimmanager.hasNimType("DVB-T") or nimmanager.hasNimType("DVB-C") or nimmanager.hasNimType("ATSC"):
		return PluginDescriptor(name=_("Signal Finder"), description=_("Helps setting up your signal"), where=PluginDescriptor.WHERE_MENU, needsRestart=False, fnc=SatfinderStart)
	else:
		return []
