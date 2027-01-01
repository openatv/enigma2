from importlib.util import find_spec, module_from_spec
from sys import modules
from types import SimpleNamespace
from unittest.mock import Mock
import pytest

from Tools.ASCIItranslit import legacyEncode
from Tools.ISO639 import ISO639Language
from Tools.TolerantDict import TolerantDict
from Tools.UnitConversions import UnitMultipliers, UnitScaler
from Tools.XMLTools import stringToXML


@pytest.mark.parametrize("text, expected", [
	("Tom & Jerry", "Tom &amp; Jerry"),
	("<a href=\"x\">it's</a>", "&lt;a href=&quot;x&quot;&gt;it&apos;s&lt;/a&gt;"),
	("a\x00b\x0bc\ud800d", "abcd"),
	("line\n\ttab", "line\n\ttab"),
])
def testStringToXML(text, expected):
	assert stringToXML(text) == expected


@pytest.mark.parametrize("scaleTable, number, expected", [
	(UnitMultipliers.Si, 5000, ("5", "k")),
	(UnitMultipliers.Si, 9999000, ("9999", "k")),
	(UnitMultipliers.Si, 10000000, ("10", "M")),
	(UnitMultipliers.Si, -5000, ("-5", "k")),
	(UnitMultipliers.Iec, 2048, ("2", "Ki")),
])
def testUnitScaler(scaleTable, number, expected):
	assert UnitScaler(scaleTable)(number) == expected


@pytest.mark.parametrize("text, expected", [
	("News", "NEWS"),
	("a b/c:d", "A_B_C_D"),
	("what?*", "WHAT__"),
	("\u65e5", "_"),
])
def testLegacyEncode(text, expected):
	assert legacyEncode(text) == expected


@pytest.mark.parametrize("text, expected", [
	("de", "German"),
	("deu", "German"),
	("GER", "German"),
	("German", "German"),
	("eng stereo", "English"),
	("fra Dolby Digital 2.0", "French"),
	("xx", "Undetermined"),
	("", "Undetermined"),
])
def testDetermineLanguage(text, expected):
	assert ISO639Language().determineLanguage(text) == expected


@pytest.mark.parametrize("key, tolerance, expected", [
	(100, 0, (100, "a")),
	(104, 5, (100, "a")),
	(107, 5, (110, "b")),
	(95, 5, (100, "a")),
	(94, 5, (None, None)),
	(150, 5, (None, None)),
])
def testTolerantDictNearest(key, tolerance, expected):
	assert TolerantDict({110: "b", 100: "a"}).get_within(key, tolerance) == expected


def testTolerantDictWindow():
	entries = TolerantDict({120: "c", 110: "b", 100: "a"})
	assert entries.get_all_in_window(105, 5) == [(100, "a"), (110, "b")]
	assert entries.get_all_in_window(50, 5) == []


@pytest.fixture
def popupNotifications(monkeypatch):
	# Load the real queues in isolation without importing GUI screens.
	monkeypatch.setitem(modules, "Screens.MessageBox", SimpleNamespace(MessageBox=object))
	monkeypatch.setitem(modules, "Screens.Toast", SimpleNamespace(Toast=object))
	spec = find_spec("Tools.Notifications")
	notifications = module_from_spec(spec)
	spec.loader.exec_module(notifications)
	return notifications


def testReplaceClosedPopup(popupNotifications):
	popupId = "EpgRefreshStartNotificationId"
	closed = SimpleNamespace(close=Mock())
	other = SimpleNamespace(execing=True, close=Mock())
	current = popupNotifications.current_notifications
	current.extend(((popupId, closed), ("Other", other)))
	popupNotifications.AddPopup("Refresh started", 2, 4, popupId)
	closed.close.assert_not_called()
	other.close.assert_not_called()
	assert current == [("Other", other)]
	assert [x[4] for x in popupNotifications.notifications] == [popupId]


def testRemovePopupDuringClose(popupNotifications):
	current = popupNotifications.current_notifications
	dialogs = []
	for active in (True, False):
		dialog = SimpleNamespace(execing=active, close=Mock())
		dialogs.append(dialog)
		entry = ("Refresh", dialog)
		dialog.close.side_effect = lambda entry=entry: popupNotifications.removeCurrentNotification(entry)
		current.append(entry)
	popupNotifications.RemovePopup("Refresh")
	for dialog in dialogs:
		dialog.close.assert_called_once_with()
	assert not current


def testReplaceQueuedPopups(popupNotifications):
	pending = popupNotifications.notifications
	for popupId in ("Refresh", "Refresh", "Other"):
		popupNotifications.AddNotificationWithID(popupId, object)
	callback = Mock()
	popupNotifications.AddPopupWithCallback(callback, "Updated", 2, 4, "Refresh")
	assert [x[4] for x in pending] == ["Other", "Refresh"]
	assert pending[-1][0] is callback
	callback.assert_not_called()


def testRemoveEqualNotificationsByIdentity(popupNotifications):
	# Screens are dictionaries and can compare equal despite being different dialogs.
	first = ("Refresh", {})
	second = ("Refresh", {})
	current = popupNotifications.current_notifications
	current.extend((first, second))
	popupNotifications.removeCurrentNotification(second)
	assert len(current) == 1 and current[0] is first
