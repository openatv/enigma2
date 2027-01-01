import pytest

from Components.TimeshiftStorage import formatTimeshiftMetadata, getTimeshiftParts, parseTimeshiftMetadata
from Tools.MovieInfoParser import MovieMetaInfo, getExtendedMovieDescription


@pytest.fixture
def recording(tmp_path):
	path = tmp_path / "My_Movie.ts"
	path.write_bytes(b"0123456789")
	return path


def testTimeshiftMetadataRoundTrip():
	metadata = {"service": "1:0:1:6DD2:44D:1:C00000:0:0:0:", "name": "News", "description": "Today", "begin": 1800000000, "tags": "a b", "serviceData": "f:0", "packetSize": 192, "scrambled": 1}
	assert parseTimeshiftMetadata(formatTimeshiftMetadata(metadata)) == metadata


def testTimeshiftMetadataKeepsOneLinePerField():
	metadata = parseTimeshiftMetadata(formatTimeshiftMetadata({"name": "Two\nlines", "begin": 5}))
	assert (metadata["name"], metadata["begin"], metadata["packetSize"]) == ("Two lines", 5, 188)


def testTimeshiftMetadataIncomplete():
	with pytest.raises(ValueError):
		parseTimeshiftMetadata("service\nname\n")


def testTimeshiftParts(recording):
	path = str(recording)
	(recording.parent / "My_Movie.ts.001").write_bytes(b"01234")
	assert getTimeshiftParts(path) == [(path, 10), (f"{path}.001", 5)]
	assert getTimeshiftParts(path, limit=8) == [(path, 8)]
	assert getTimeshiftParts(path, limit=12) == [(path, 10), (f"{path}.001", 2)]
	with pytest.raises(FileNotFoundError):
		getTimeshiftParts(path, limit=16)


def testTimeshiftPartsEmpty(recording):
	recording.write_bytes(b"")
	with pytest.raises(OSError):
		getTimeshiftParts(str(recording))
	assert getTimeshiftParts(str(recording), allowEmpty=True) == [(str(recording), 0)]


def testMetaWithoutFile(recording):
	info = MovieMetaInfo(str(recording))
	assert info.get(1, "default") == "default"
	lines = info.update({1: "New\ntitle"}, service="1:0:1").split("\n")
	assert lines[0] == "1:0:1"
	assert lines[1] == "New title"
	assert lines[3] == str(int(recording.stat().st_mtime))


def testMetaUpdateKeepsOtherLines(recording):
	(recording.parent / "My_Movie.ts.meta").write_text("ref\nTitle\nText\n123\ntag\n42\n\nf:0\n188\n", encoding="utf-8")
	assert MovieMetaInfo(str(recording)).update({1: "Other"}) == "ref\nOther\nText\n123\ntag\n42\n\nf:0\n188\n"


@pytest.mark.parametrize("name, data, expected", [
	("My_Movie.txt", "\ufeffGrüße".encode(), "Grüße"),
	("My_Movie.ts.txt", "Grüße".encode("latin-1"), "Grüße"),
	("My_Movie.info", b"Info", "Info"),
	("Other.txt", b"Other", ""),
])
def testExtendedDescription(recording, name, data, expected):
	(recording.parent / name).write_bytes(data)
	assert getExtendedMovieDescription(str(recording)) == ("My Movie", expected)
