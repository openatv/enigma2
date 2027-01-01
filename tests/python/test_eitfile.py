from datetime import datetime

import pytest

from Tools.EITFile import EITFile

START = datetime(1993, 10, 13, 12, 45, 0)  # The example date of EN 300 468.


def build(title="Title", short="", extended="", lang="deu", eventId=0x1234, duration=6330):
	return bytes(EITFile("", lang, eventId, START, duration, title, short, extended).Data.b)


def descriptors(data):
	result = []
	position = 12
	while position < len(data):
		length = data[position + 1]
		result.append((data[position], data[position + 2:position + 2 + length]))
		position += 2 + length
	assert position == len(data)
	return result


def testHeader():
	data = build()
	assert data[:2] == b"\x12\x34"
	assert data[2:7] == bytes.fromhex("C079124500")
	assert data[7:10] == bytes.fromhex("014530")
	assert ((data[10] & 0x0F) << 8 | data[11]) == len(data) - 12


def testShortDescriptor():
	tag, content = descriptors(build("Täter", "Kurz"))[0]
	title = b"\x15" + "Täter".encode()
	short = b"\x15Kurz"
	assert tag == 0x4D
	assert content == b"deu" + bytes([len(title)]) + title + bytes([len(short)]) + short


def testExtendedTextIsSplit():
	text = "äöü€" * 200
	parts = [x for tag, x in descriptors(build(extended=text)) if tag == 0x4E]
	assert len(parts) > 1
	assert [x[0] >> 4 for x in parts] == list(range(len(parts)))
	assert {x[0] & 0x0F for x in parts} == {len(parts) - 1}
	# After number, language, item length, text length and the character set selector.
	assert "".join(x[7:].decode("utf-8") for x in parts) == text


def testLongTextsFitIntoOneEvent():
	data = build("ä" * 500, "ö" * 500, "€" * 5000)
	assert len(data) - 12 <= 0xFFF
	for tag, content in descriptors(data):
		if tag == 0x4E:
			content[7:].decode("utf-8")


@pytest.mark.parametrize("arguments", [{"title": ""}, {"lang": "de"}, {"lang": "d1u"}, {"eventId": 0x10000}])
def testInvalidArguments(arguments):
	with pytest.raises(ValueError):
		build(**arguments)
