"""Standby must release the tuner when the time comes from NTP (issue #4131).

The C++ part of enigma2 and most Components are replaced by mocks, so only
the Python logic of Screens/Standby.py and Screens/ButtonSetup.py is tested.
"""
import builtins
import importlib.abc
import importlib.machinery
import os
import sys
from unittest import mock

import pytest

_LIB = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "..", "lib", "python"))
_REAL = ("Screens", "Screens.Screen", "Screens.MessageBox", "Screens.Standby", "Screens.ButtonSetup")
_MOCKED = ("enigma", "Components", "Tools", "Screens", "GlobalActions", "ServiceReference", "Plugins",
	"RecordTimer", "Navigation", "NavigationInstance", "skin", "keyids", "Scheduler", "StartEnigma")


class _MockFinder(importlib.abc.MetaPathFinder, importlib.abc.Loader):
	def find_spec(self, name, path, target=None):
		if name in _REAL or name.split(".")[0] not in _MOCKED:
			return None
		return importlib.machinery.ModuleSpec(name, self, is_package=True)

	def create_module(self, spec):
		module = mock.MagicMock(name=spec.name)
		module.__path__ = []
		module.__spec__ = spec
		module.__name__ = spec.name
		return module

	def exec_module(self, module):
		pass


@pytest.fixture
def e2():
	"""Import the real Screens.Standby and Screens.ButtonSetup with everything else mocked."""
	saved = dict(sys.modules)
	finder = _MockFinder()
	sys.meta_path.insert(0, finder)
	sys.path.insert(0, _LIB)
	for name in [n for n in sys.modules if n.split(".")[0] in _MOCKED]:
		del sys.modules[name]
	patches = [mock.patch.object(builtins, "_", lambda text: text, create=True),
		mock.patch.object(builtins, "ngettext", lambda single, plural, count: single if count == 1 else plural, create=True)]
	for patch in patches:
		patch.start()
	try:
		import Screens.Standby as standby
		import Screens.ButtonSetup as buttonSetup
		yield standby, buttonSetup
	finally:
		for patch in patches:
			patch.stop()
		sys.meta_path.remove(finder)
		sys.path.remove(_LIB)
		sys.modules.clear()
		sys.modules.update(saved)


def _standby(standby, syncTimeUsing, timeReady):
	standby.config.misc.SyncTimeUsing.value = syncTimeUsing
	timeHandler = mock.MagicMock()
	timeHandler.ready.return_value = timeReady
	standby.eDVBLocalTimeHandler.getInstance.return_value = timeHandler
	standby.BoxInfo.getItem.return_value = False
	standby.exists = mock.MagicMock(return_value=False)
	standby.harddiskmanager.HDDList.return_value = []
	session = mock.MagicMock()
	session.current_dialog = mock.MagicMock(spec=[])  # No pauseService(): not a movie player.
	session.allDialogs = []
	session.pipshown = False
	session.nav.getCurrentlyPlayingServiceOrGroup.return_value = mock.MagicMock()  # Startup service is playing.
	standby.Standby2(session)
	return session, timeHandler


def test_ntp_time_not_ready_stops_service(e2):
	"""Boot to standby with NTP time: the time handler is not ready yet and will not
	emit m_timeUpdated, so the service (and tuner) must be stopped right away."""
	standby, _ = e2
	session, timeHandler = _standby(standby, "1", timeReady=False)
	session.nav.stopService.assert_called_once_with()
	timeHandler.m_timeUpdated.get.return_value.append.assert_not_called()


def test_transponder_time_not_ready_waits_for_time(e2):
	"""With transponder time the service keeps running until the time is received."""
	standby, _ = e2
	session, timeHandler = _standby(standby, "0", timeReady=False)
	session.nav.stopService.assert_not_called()
	timeHandler.m_timeUpdated.get.return_value.append.assert_called_once()


def test_time_ready_stops_service(e2):
	standby, _ = e2
	session, _ = _standby(standby, "0", timeReady=True)
	session.nav.stopService.assert_called_once_with()
