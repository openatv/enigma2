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
