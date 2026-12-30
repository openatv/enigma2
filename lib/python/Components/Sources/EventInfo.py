from time import time

from enigma import eEPGCache, eServiceCenter, eServiceReference, iPlayableService, iServiceInformation

from Components.Element import cached
from Components.PerServiceDisplay import PerServiceBase
from Components.Sources.Source import Source


# Fake eServiceEvent to fill Event_Now and Event_Next in Infobar for Streams.
#
class pServiceEvent:
	NOW = 0
	NEXT = 1

	def __init__(self, info, nowOrNext, service):
		self.nowOrNext = nowOrNext
		self.m_EventNameNow = ""
		self.m_EventNameNext = ""
		self.m_ShortDescriptionNow = ""
		self.m_ShortDescriptionNext = ""
		self.m_ExtendedDescriptionNow = ""
		self.m_ExtendedDescriptionNext = ""
		self.m_Begin = int(time())
		self.m_Duration = 0

		isPtr = not isinstance(service, eServiceReference)
		sTagTitle = info.getInfoString(iServiceInformation.sTagTitle) if isPtr else info.getInfoString(service, iServiceInformation.sTagTitle)
		if sTagTitle:
			sTagTitleList = sTagTitle.split(" - ")
			element1 = sTagTitleList[0] if len(sTagTitleList) >= 1 else ""
			element2 = sTagTitleList[1] if len(sTagTitleList) >= 2 else ""
			element3 = sTagTitleList[2] if len(sTagTitleList) >= 3 else ""
			if element3 == "":
				self.m_EventNameNow = element1
				self.m_EventNameNext = element2
			if element3 != "":
				self.m_EventNameNow = "%s - %s" % (element1, element2)
				self.m_EventNameNext = element3
		sTagGenre = info.getInfoString(iServiceInformation.sTagGenre) if isPtr else info.getInfoString(service, iServiceInformation.sTagGenre)
		if sTagGenre:
			element4 = sTagGenre
			self.m_ShortDescriptionNow = element4
		sTagOrganization = info.getInfoString(iServiceInformation.sTagOrganization) if isPtr else info.getInfoString(service, iServiceInformation.sTagOrganization)
		if sTagOrganization:
			element5 = sTagOrganization
			self.m_ExtendedDescriptionNow = element5
		sTagLocation = info.getInfoString(iServiceInformation.sTagLocation) if isPtr else info.getInfoString(service, iServiceInformation.sTagLocation)
		if sTagLocation:
			element6 = sTagLocation
			self.m_ExtendedDescriptionNow += "\n\n" + element6

		seek = service and isPtr and service.seek()
		if seek:
			length = seek.getLength()
			pos = seek.getPlayPosition()
			if pos[0] == 0:
				self.m_Begin = int(time()) - pos[1] // 90000
			if length[0] == 0:
				self.m_Duration = length[1] // 90000

	def getEventName(self):
		return self.m_EventNameNow if self.nowOrNext == self.NOW else self.m_EventNameNext

	def getShortDescription(self):
		return self.m_ShortDescriptionNow if self.nowOrNext == self.NOW else self.m_ShortDescriptionNext

	def getExtendedDescription(self):
		return self.m_ExtendedDescriptionNow if self.nowOrNext == self.NOW else self.m_ExtendedDescriptionNext

	def getBeginTime(self):
		return self.m_Begin if self.nowOrNext == self.NOW else 0

	def getDuration(self):
		return self.m_Duration if self.nowOrNext == self.NOW else 0

	def getEventId(self):
		return 0

	def getBeginTimeString(self):
		return ""

	def getExtraEventData(self):
		return None

	def getCridData(self, types):
		return []

	def getEPGSource(self):
		return ""

	def getGenreDataList(self):
		return []

	def getParentalData(self):
		return None

	def getParentalDataList(self):
		return []

	def getPdcPil(self):
		return 0

	def getRunningStatus(self):
		return 0


class EventInfo(PerServiceBase, Source):
	NOW = 0
	NEXT = 1
	ALL_CRIDS = 0x7FFFFFFE  # The mask for getCridData() that selects every type.

	def __init__(self, navcore, nowOrNext):
		self.nowOrNext = nowOrNext
		self.__service = None
		self.refresh = True
		self.__meta = {}
		Source.__init__(self)
		PerServiceBase.__init__(self, navcore, {
			iPlayableService.evStart: self.gotEvent,
			iPlayableService.evUpdatedEventInfo: self.gotEvent,
			iPlayableService.evUpdatedInfo: self.gotEvent,
			iPlayableService.evUpdateTags: self.gotEvent,
			iPlayableService.evEnd: self.gotEvent
		}, with_event=True)
		self.epgQuery = eEPGCache.getInstance().lookupEventTime
		self.pushedEvent = False  # What the receivers were last given of the event, False when that is not known.
		self.fetchedEvent = None  # Holds the event while it is passed on, so that the receivers do not look it up again.

	@cached
	def getEvent(self):
		if self.fetchedEvent:
			return self.fetchedEvent[0]
		isPtr = not isinstance(self.__service, eServiceReference)
		service = self.navcore.getCurrentService() if isPtr else self.__service
		if isPtr:
			info = service and service.info()
			result = info and info.getEvent(self.nowOrNext)
		else:
			info = eServiceCenter.getInstance().info(self.__service)
			result = info and info.getEvent(self.__service, self.nowOrNext)
		if info:
			if not result or result.getEventName() == "":
				serviceRef = info.getInfoString(iServiceInformation.sServiceref) if isPtr else self.__service.toString()
				result = self.epgQuery(eServiceReference(serviceRef), -1, self.nowOrNext and 1 or 0)
				if not result and serviceRef.split(":")[0] in ["4097", "5001", "5002", "5003"]:  # No EPG try to get meta.
					serviceEvent = pServiceEvent(info, self.nowOrNext, service)
					if serviceEvent.getEventName():
						return serviceEvent
		return result

	event = property(getEvent)

	def getEventKey(self, event):  # Everything of the event that a converter can show.
		try:
			return event and (event.getEventId(), event.getBeginTime(), event.getDuration(), event.getEventName(), event.getShortDescription(), event.getExtendedDescription(), event.getExtraEventData(), event.getEPGSource(), event.getRunningStatus(), event.getPdcPil(), event.getParentalDataList(), event.getGenreDataList(), event.getCridData(self.ALL_CRIDS))
		except AttributeError:
			return False

	def gotEvent(self, what):
		if what == iPlayableService.evEnd and not self.__service:
			self.__meta = {}
			self.refresh = False
			self.pushedEvent = None
			self.changed((self.CHANGED_CLEAR,))
		else:
			self.__service = None
			event = self.getEvent()
			key = self.getEventKey(event)
			if what == iPlayableService.evUpdatedInfo and key is not False and key == self.pushedEvent:
				return  # The service information changed, the event did not.
			self.pushedEvent = key
			self.__meta = {}
			self.refresh = True
			self.fetchedEvent = (event,)
			try:
				self.changed((self.CHANGED_ALL,))
			finally:
				self.fetchedEvent = None

	def destroy(self):
		PerServiceBase.destroy(self)
		Source.destroy(self)

	def updateSource(self, ref):
		self.__meta = {}
		self.pushedEvent = False
		if not ref:
			self.__service = None
			self.refresh = False
			self.changed((self.CHANGED_CLEAR,))
			return
		self.__service = ref
		self.refresh = True
		self.changed((self.CHANGED_ALL,))

	def refreshData(self):  # will be overwritten by plugins
		pass

	def getMeta(self, key=None):
		if key is None:
			return self.__meta if isinstance(self.__meta, dict) else {}
		if self.refresh:
			self.refresh = False
			self.refreshData()
		return self.__meta.get(key) if isinstance(self.__meta, dict) else None

	def setMeta(self, meta):  # will be called by plugins
		self.refresh = False
		self.__meta = meta if isinstance(meta, dict) else {}
		if self.__meta and self.__meta.get("source_key"):
			self.changed((self.CHANGED_ALL,))
