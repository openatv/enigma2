from datetime import datetime

import pytest

import timer

DAILY = 0x7F
SATURDAY = 1 << 5


def timestamp(text):
	return int(datetime.strptime(text, "%Y-%m-%d %H:%M").timestamp())


def nextRun(monkeypatch, begin, end, repeated, now):
	monkeypatch.setattr(timer, "time", lambda: timestamp(now))
	entry = timer.TimerEntry(timestamp(begin), timestamp(end))
	entry.repeated = repeated
	entry.processRepeated()
	return tuple(datetime.fromtimestamp(x).strftime("%Y-%m-%d %H:%M") for x in (entry.begin, entry.end))


# In 2027 the clock skips 02:00-03:00 on Sunday, March 28 and repeats it on Sunday, October 31.
@pytest.mark.parametrize("begin, end, repeated, now, expected", [
	pytest.param("2027-03-01 20:15", "2027-03-01 21:15", DAILY, "2027-03-02 12:00", ("2027-03-02 20:15", "2027-03-02 21:15"), id="daily"),
	pytest.param("2027-03-01 20:15", "2027-03-01 21:15", DAILY, "2027-03-02 20:30", ("2027-03-02 20:15", "2027-03-02 21:15"), id="daily-running"),
	pytest.param("2027-03-06 20:15", "2027-03-06 21:15", SATURDAY, "2027-03-07 12:00", ("2027-03-13 20:15", "2027-03-13 21:15"), id="weekly"),
	pytest.param("2027-03-01 23:30", "2027-03-02 00:30", DAILY, "2027-03-02 12:00", ("2027-03-02 23:30", "2027-03-03 00:30"), id="midnight"),
	pytest.param("2027-03-26 20:15", "2027-03-26 21:15", DAILY, "2027-03-28 12:00", ("2027-03-28 20:15", "2027-03-28 21:15"), id="spring"),
	pytest.param("2027-10-29 20:15", "2027-10-29 21:15", DAILY, "2027-10-31 12:00", ("2027-10-31 20:15", "2027-10-31 21:15"), id="autumn"),
	pytest.param("2027-03-26 01:30", "2027-03-26 03:30", DAILY, "2027-03-27 12:00", ("2027-03-28 01:30", "2027-03-28 03:30"), id="across-missing-hour"),
	pytest.param("2027-03-26 02:30", "2027-03-26 03:30", DAILY, "2027-03-27 12:00", ("2027-03-29 02:30", "2027-03-29 03:30"), id="begin-in-missing-hour"),
	pytest.param("2027-03-26 01:30", "2027-03-26 02:30", DAILY, "2027-03-27 12:00", ("2027-03-29 01:30", "2027-03-29 02:30"), id="end-in-missing-hour"),
	pytest.param("2027-03-26 02:10", "2027-03-26 02:50", DAILY, "2027-03-27 12:00", ("2027-03-29 02:10", "2027-03-29 02:50"), id="both-in-missing-hour"),
	pytest.param("2027-03-20 23:45", "2027-03-21 02:15", SATURDAY, "2027-03-21 12:00", ("2027-04-03 23:45", "2027-04-04 02:15"), id="weekly-end-in-missing-hour"),
])
def testProcessRepeated(monkeypatch, begin, end, repeated, now, expected):
	assert nextRun(monkeypatch, begin, end, repeated, now) == expected


def testProcessRepeatedKeepsSingleTimer(monkeypatch):
	assert nextRun(monkeypatch, "2027-03-01 20:15", "2027-03-01 21:15", 0, "2027-03-02 12:00") == ("2027-03-01 20:15", "2027-03-01 21:15")


class Entry(timer.TimerEntry):
	def __init__(self, begin, end):
		timer.TimerEntry.__init__(self, timestamp(begin), timestamp(end))
		self.activations = 0
		self.log_entries = []

	def getNextActivation(self):
		return self.end if self.state == self.StateRunning else self.begin

	def activate(self):
		self.activations += 1
		return True


@pytest.fixture
def clock(monkeypatch):
	def setClock(text):
		monkeypatch.setattr(timer, "time", lambda: timestamp(text))

	setClock("2027-03-02 12:00")
	return setClock


def testFutureTimerWaits(clock):
	timers = timer.Timer()
	entry = Entry("2027-03-02 20:15", "2027-03-02 21:15")
	timers.addTimerEntry(entry)
	assert timers.timer_list == [entry]
	assert timers.processed_timers == []
	assert entry.activations == 0


def testPastTimerIsNotActivated(clock):
	timers = timer.Timer()
	entry = Entry("2027-03-01 20:15", "2027-03-01 21:15")
	timers.addTimerEntry(entry)
	assert timers.timer_list == []
	assert timers.processed_timers == [entry]
	assert entry.state == entry.StateEnded
	assert entry.activations == 0


def testDisabledTimerIsNotActivated(clock):
	timers = timer.Timer()
	entry = Entry("2027-03-02 11:00", "2027-03-02 13:00")
	entry.disable()
	timers.addTimerEntry(entry)
	assert timers.timer_list == []
	assert timers.processed_timers == [entry]
	assert entry.activations == 0


def testTimersAreSorted(clock):
	timers = timer.Timer()
	late = Entry("2027-03-02 22:00", "2027-03-02 23:00")
	early = Entry("2027-03-02 20:00", "2027-03-02 21:00")
	timers.addTimerEntry(late)
	timers.addTimerEntry(early)
	assert [x.begin for x in timers.timer_list] == [early.begin, late.begin]


def testRepeatedTimerIsScheduledAgain(clock):
	timers = timer.Timer()
	entry = Entry("2027-03-02 20:15", "2027-03-02 21:15")
	entry.repeated = DAILY
	entry.state = entry.StateRunning
	timers.timer_list = [entry]
	clock("2027-03-02 21:15")
	timers.calcNextActivation()
	assert timers.timer_list == [entry]
	assert entry.state == entry.StateWaiting
	assert entry.begin == timestamp("2027-03-03 20:15")
	assert entry.end == timestamp("2027-03-03 21:15")


def testCleanupDailyKeepsRecentTimers(clock):
	timers = timer.Timer()
	old = Entry("2027-02-01 20:15", "2027-02-01 21:15")
	recent = Entry("2027-03-01 20:15", "2027-03-01 21:15")
	disabledSeries = Entry("2027-02-01 20:15", "2027-02-01 21:15")
	disabledSeries.disabled = True
	disabledSeries.repeated = DAILY
	timers.processed_timers = [old, disabledSeries, recent]
	timers.cleanupDaily(7)
	assert [id(x) for x in timers.processed_timers] == [id(disabledSeries), id(recent)]


def testCleanupLogRemovesOldEntries(clock):
	entry = Entry("2027-03-02 20:15", "2027-03-02 21:15")
	entry.log_entries = [(timestamp("2027-02-01 12:00"), 0, "old"), (timestamp("2027-03-01 12:00"), 0, "recent")]
	timer.Timer().cleanupLog(entry, 7)
	assert [x[2] for x in entry.log_entries] == ["recent"]
