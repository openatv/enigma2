"""Deep standby while a recording is running (issue #3441).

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


def _session(recording=True):
	session = mock.MagicMock()
	session.nav.getRecordings.return_value = [mock.MagicMock()] if recording else []
	session.nav.RecordTimer.getNextRecordingTime.return_value = -1
	return session


def _prepare(standby, inStandby):
	standby.inStandby = mock.MagicMock() if inStandby else None
	standby.quitMainloop = mock.MagicMock()
	standby.job_manager.getPendingJobs.return_value = []
	standby.BoxInfo.getItem.return_value = False
	standby.eStreamServer.getInstance.return_value.getConnectedClients.return_value = []
	standby.Screens.InfoBar.InfoBar = None


def test_deep_standby_in_standby_waits_for_recording(e2):
	"""In standby a deep standby request (e.g. OpenWebif powerstate=1) must not stop a running recording."""
	standby, _ = e2
	_prepare(standby, inStandby=True)
	session = _session(recording=True)
	with mock.patch.object(standby.Screen, "close") as close:
		screen = standby.TryQuitMainloop(session, standby.QUIT_SHUTDOWN)
		standby.quitMainloop.assert_not_called()
		session.nav.getRecordingsCheckBeforeActivateDeepStandby.assert_called_once_with()
		screen.closeWithoutShutdown()
		close.assert_called_once_with(screen, False)
	standby.quitMainloop.assert_not_called()


def test_deep_standby_in_standby_without_recording_shuts_down(e2):
	standby, _ = e2
	_prepare(standby, inStandby=True)
	session = _session(recording=False)
	standby.TryQuitMainloop(session, standby.QUIT_SHUTDOWN)
	standby.quitMainloop.assert_called_once_with(standby.QUIT_SHUTDOWN)
	session.nav.getRecordingsCheckBeforeActivateDeepStandby.assert_not_called()


def test_hotkey_deep_standby_uses_power_key_action(e2):
	"""A hotkey set to "Deep Standby" must use the power key's deepstandby action, not TryQuitMainloop."""
	_, buttonSetup = e2
	deepstandby = mock.MagicMock()
	buttonSetup.globalActionMap.actions = {"deepstandby": deepstandby}
	infobar = mock.MagicMock()
	buttonSetup.InfoBarButtonSetup.execButtonSetupProtected(infobar, ("Deep Standby", "Module/Screens.Standby/TryQuitMainloop/1"))
	deepstandby.assert_called_once_with()
	infobar.session.open.assert_not_called()


def test_hotkey_restart_still_opens_try_quit_mainloop(e2):
	_, buttonSetup = e2
	deepstandby = mock.MagicMock()
	buttonSetup.globalActionMap.actions = {"deepstandby": deepstandby}
	infobar = mock.MagicMock()
	buttonSetup.InfoBarButtonSetup.execButtonSetupProtected(infobar, ("Restart", "Module/Screens.Standby/TryQuitMainloop/2"))
	deepstandby.assert_not_called()
	infobar.session.open.assert_called_once()
