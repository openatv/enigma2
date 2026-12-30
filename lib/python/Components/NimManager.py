from copy import deepcopy
from datetime import datetime
from os import F_OK, access
from os.path import exists, join
from time import localtime, mktime
from xml.etree.ElementTree import parse

from enigma import eDVBDB, eDVBResourceManager, eDVBSatelliteDiseqcParameters as diseqcParam, eDVBSatelliteEquipmentControl as secClass, eDVBSatelliteRotorParameters as rotorParam, eDVBSatelliteSwitchParameters as switchParam, eEnv, getLinkedSlotID, iDVBFrontend, isFBCLink

from Components.config import ConfigDateTime, ConfigFloat, ConfigInteger, ConfigNothing, ConfigOnOff, ConfigSatlist, ConfigSelection, ConfigSubDict, ConfigSubList, ConfigSubsection, ConfigText, ConfigYesNo, config
from Components.SystemInfo import BoxInfo
from Tools.BoundFunction import boundFunction
from Tools.Directories import fileReadLine, fileReadLines, fileWriteLine

MODULE_NAME = __name__.split(".")[-1]

# LNB65 3601 All satellites 1 (USALS)
# LNB66 3602 All satellites 2 (USALS)
# LNB67 3603 All satellites 3 (USALS)
# LNB68 3604 All satellites 4 (USALS)
# LNB69 3605 Selecting satellites 1 (USALS)
# LNB70 3606 Selecting satellites 2 (USALS)
#
MAX_LNB_WILDCARDS = 7
MAX_ORBITPOSITION_WILDCARDS = 7
ORBITPOSITION_LIMIT = 3600  # Magic number.
iDVBFrontendDict = {
	iDVBFrontend.feSatellite: "DVB-S",
	iDVBFrontend.feCable: "DVB-C",
	iDVBFrontend.feTerrestrial: "DVB-T",
	iDVBFrontend.feATSC: "ATSC",
}
maxFixedLnbPositions = 0  # NOTE: This value is changed within this code.


def getConfigSatlist(orbPos, satList):
	defaultOrbPos = None
	for sat in satList:
		if sat[0] == orbPos:
			defaultOrbPos = orbPos
			break
	return ConfigSatlist(satList, defaultOrbPos)


def orbitalPositionInList(orbitalPosition, orbitalPositionList):
	"""Return whether an orbital position is an exact member of a saved ConfigText list."""
	positions = str(orbitalPositionList).strip("[]").replace(",", " ").split()
	return str(orbitalPosition) in positions


def isPolarizationDependentDiseqc(lnb):
	"""Capability/configuration check shared with optional scan plugins."""
	return (hasattr(secClass, "setCommittedCommandByPolarization")
		and lnb.lof.value != "unicable" and lnb.diseqcMode.value != "none"
		and bool(getattr(getattr(lnb, "diseqcPortByPolarization", None), "value", False)))


def inputPowerSlotForNim(slotid, nimmgr=None):
	if nimmgr is None:
		nimmgr = nimManager
	if isFBCLink(slotid):
		linkedSlot = getLinkedSlotID(slotid)
		if linkedSlot >= 0:
			return linkedSlot
		if 0 <= slotid < len(nimmgr.nim_slots):
			rootSlot = nimmgr.nim_slots[slotid].getFBCRootId(nimmgr.nim_slots)
			if rootSlot is not None:
				return rootSlot
	return slotid


def canMeasureInputPowerForNim(slotid, nimmgr=None):
	resourceManager = eDVBResourceManager.getInstance()
	return bool(resourceManager and resourceManager.canMeasureFrontendInputPower(inputPowerSlotForNim(slotid, nimmgr)))


class UnicableSubDict(ConfigSubDict):  # Creates the settings of a Unicable manufacturer on first use.
	def __init__(self, products, create):
		ConfigSubDict.__init__(self)
		self.products = products
		self.create = create

	def __missing__(self, manufacturer):
		if manufacturer not in self.products:
			raise KeyError(manufacturer)
		self[manufacturer] = self.create(manufacturer)
		return dict.__getitem__(self, manufacturer)

	def __contains__(self, manufacturer):
		return dict.__contains__(self, manufacturer) or manufacturer in self.products

	def get(self, manufacturer, default=None):
		return self[manufacturer] if manufacturer in self else default

	def getSavedValue(self):
		values = {key: value for key, value in self.stored_values.items() if not dict.__contains__(self, key)}
		values.update(ConfigSubDict.getSavedValue(self))
		return values

	savedValue = property(getSavedValue, ConfigSubDict.setSavedValue)
	saved_value = property(getSavedValue, ConfigSubDict.setSavedValue)


class SecConfigure:
	def __init__(self, nimmgr):
		self.NimManager = nimmgr
		self.configuredSatellites = set()
		self.update()

	def getConfiguredSats(self):
		return self.configuredSatellites

	def addSatellite(self, sec, orbpos):
		sec.addSatellite(orbpos)
		self.configuredSatellites.add(orbpos)

	def addLNBSimple(self, sec, slotid, diseqcmode, toneburstmode=diseqcParam.NO, diseqcpos=diseqcParam.SENDNO, orbpos=0, longitude=0, latitude=0, loDirection=0, laDirection=0, turningSpeed=rotorParam.FAST, useInputPower=True, inputPowerDelta=50, fastDiSEqC=False, setVoltageTone=True, diseqc13V=False, CircularLNB=False):
		if orbpos is None or orbpos == 3600 or orbpos == 3601:
			return
		if sec.addLNB():
			print("[NimManager] No space left on 'm_lnbs' (max of 144 LNBs exceeded)!")
			return
		# Simple defaults.
		tunermask = 1 << slotid
		if slotid in self.equal:
			for slot in self.equal[slotid]:
				tunermask |= (1 << slot)
		if slotid in self.linked:
			for slot in self.linked[slotid]:
				tunermask |= (1 << slot)
		sec.setLNBSatCR(-1)
		sec.setLNBSatCRpin(-1)
		sec.setLNBSatCRTuningAlgo(0)
		sec.setLNBBootupTime(0)
		sec.setLNBSatCRpositionnumber(1)
		sec.setLNBLOFL(CircularLNB and 10750000 or 9750000)
		sec.setLNBLOFH(CircularLNB and 10750000 or 10600000)
		sec.setLNBThreshold(CircularLNB and 10750000 or 11700000)
		sec.setLNBIncreasedVoltage(False)
		sec.setRepeats(0)
		sec.setFastDiSEqC(fastDiSEqC)
		sec.setSeqRepeat(False)
		sec.setCommandOrder(0)
		# User values.
		sec.setDiSEqCMode(3 if diseqcmode == 4 else diseqcmode)
		sec.setToneburst(toneburstmode)
		sec.setCommittedCommand(diseqcpos)
		sec.setUncommittedCommand(0)  # SENDNO.
		if 0 <= diseqcmode < 3:
			self.addSatellite(sec, orbpos)
			if setVoltageTone:
				sec.setVoltageMode(switchParam.HV_13 if diseqc13V else switchParam.HV)
				sec.setToneMode(switchParam.HILO)
			else:
				# noinspection PyProtectedMember.
				sec.setVoltageMode(switchParam._14V)
				sec.setToneMode(switchParam.OFF)
		elif 3 <= diseqcmode < 5:  # DiSEqC 1.2.
			if slotid in self.satposdepends:
				for slot in self.satposdepends[slotid]:
					tunermask |= (1 << slot)
			sec.setLatitude(latitude)
			sec.setLaDirection(laDirection)
			sec.setLongitude(longitude)
			sec.setLoDirection(loDirection)
			sec.setUseInputpower(useInputPower)
			sec.setInputpowerDelta(inputPowerDelta)
			sec.setRotorTurningSpeed(turningSpeed)
			user_satList = self.NimManager.satList
			if diseqcmode == 4:
				user_satList = []
				if orbpos and isinstance(orbpos, str):
					for user_sat in self.NimManager.satList:
						if orbitalPositionInList(user_sat[0], orbpos):
							user_satList.append(user_sat)
			for sat in user_satList:
				print(f"[NimManager] Add satellite '{str(sat[0])}'.")
				self.addSatellite(sec, int(sat[0]))
				sec.setVoltageMode(switchParam.HV_13 if diseqc13V else switchParam.HV)
				sec.setToneMode(switchParam.HILO)
				sec.setRotorPosNum(0)  # USALS.
		sec.setLNBSlotMask(tunermask)

	def setSatposDepends(self, sec, nim1, nim2):
		print(f"[NimManager] Tuner '{nim1}' depends on satellite position of '{nim2}'.")
		sec.setTunerDepends(nim1, nim2)

	def linkInternally(self, slotid):
		nim = self.NimManager.getNim(slotid)
		if nim.internallyConnectableTo is not None:
			nim.setInternalLink()

	def linkNIMs(self, sec, nim1, nim2):
		print(f"[NimManager] Link tuner '{nim1}' to tuner '{nim2}'.")
		if BoxInfo.getItem("machinebuild") == "vusolo2" or nim2 == (nim1 - 1):  # For internally connect tuner A to B.
			self.linkInternally(nim1)
		sec.setTunerLinked(nim1, nim2)

	def getRoot(self, slotid, connto):
		visited = []
		while self.NimManager.getNimConfig(connto).dvbs.configMode.value in ("satposdepends", "equal", "loopthrough"):
			connto = int(self.NimManager.getNimConfig(connto).dvbs.connectedTo.value)
			if connto in visited:  # Prevent endless loop.
				return slotid
			visited.append(connto)
		return connto

	def update(self):
		sec = secClass.getInstance()
		self.configuredSatellites = set()
		for slotid in self.NimManager.getNimListOfType("DVB-S"):
			if self.NimManager.nimInternallyConnectableTo(slotid) is not None:
				self.NimManager.nimRemoveInternalLink(slotid)
		sec.clear()  # This unlinks NIMs too!
		print("[NimManager] Sec configuration cleared.")
		self.linked = {}
		self.satposdepends = {}
		self.equal = {}
		nim_slots = self.NimManager.nim_slots
		used_nim_slots = []
		try:
			for slot in nim_slots:
				if slot.frontend_id is not None:
					# Before the initial slot assignment, native slot IDs are still frontend IDs.
					frontendIndex = slot.frontend_id if self.NimManager.firstRun else slot.slot
					types = [x for x in ("DVB-C", "DVB-T", "DVB-T2", "DVB-S", "DVB-S2", "ATSC") if eDVBResourceManager.getInstance().frontendIsCompatible(frontendIndex, x)]
					if "DVB-T2" in types:  # DVB-T2 implies DVB-T support.
						types.remove("DVB-T")
					if "DVB-S2" in types:  # DVB-S2 implies DVB-S support.
						types.remove("DVB-S")
					if "DVB-S2X" in types:  # DVB-S2X implies DVB-S2 support.
						types.remove("DVB-S2")
					if len(types) > 1:
						slot.multi_type = {}
						for tunertype in types:
							slot.multi_type[str(types.index(tunertype))] = tunertype
		except Exception:
			pass
		for slot in nim_slots:
			if slot.type is not None:
				used_nim_slots.append((
					slot.slot,
					slot.description,
					(slot.canBeCompatible("ATSC") and (slot.config.atsc.configMode.value != "nothing" and True or False)) or
					(slot.canBeCompatible("DVB-S") and (slot.config.dvbs.configMode.value != "nothing" and True or False)) or
					(slot.canBeCompatible("DVB-C") and (slot.config.dvbc.configMode.value != "nothing" and True or False)) or
					(slot.canBeCompatible("DVB-T") and (slot.config.dvbt.configMode.value != "nothing" and True or False)) or
					(slot.canBeCompatible("DVB-S2") and (slot.config.dvbs.configMode.value != "nothing" and True or False)),
					slot.canBeCompatible("DVB-S2X") and (slot.config.dvbs.configMode.value != "nothing" and True or False),
					slot.frontend_id is None and -1 or slot.frontend_id))
		eDVBResourceManager.getInstance().setFrontendSlotInformations(used_nim_slots)
		if hasattr(eDVBResourceManager.getInstance(), "setFrontendInputGroups"):
			eDVBResourceManager.getInstance().setFrontendInputGroups([(x.slot, x.sharedSatInput, x.sharedCTInput) for x in nim_slots if x.frontend_id is not None])
		for slot in nim_slots:
			x = slot.slot
			if slot.canBeCompatible("DVB-S"):
				nim = slot.config.dvbs
				# Save what NIM we link to/are equal to/satposdepends to.
				# This is stored in the *value* (not index!) of the config list.
				if nim.configMode.value == "equal":
					connto = self.getRoot(x, int(nim.connectedTo.value))
					if connto not in self.equal:
						self.equal[connto] = []
					self.equal[connto].append(x)
				elif nim.configMode.value == "loopthrough":
					self.linkNIMs(sec, x, int(nim.connectedTo.value))
					connto = self.getRoot(x, int(nim.connectedTo.value))
					if connto not in self.linked:
						self.linked[connto] = []
					self.linked[connto].append(x)
				elif nim.configMode.value == "satposdepends":
					self.setSatposDepends(sec, x, int(nim.connectedTo.value))
					connto = self.getRoot(x, int(nim.connectedTo.value))
					if connto not in self.satposdepends:
						self.satposdepends[connto] = []
					self.satposdepends[connto].append(x)
		for slot in nim_slots:
			x = slot.slot
			if slot.canBeCompatible("DVB-S"):
				nim = slot.config.dvbs
				clearLastSatRotorPosition = True
				print(f"[NimManager] Slot: '{str(x)}' configmode: '{str(nim.configMode.value)}'.")
				if nim.configMode.value in ("loopthrough", "satposdepends", "nothing"):
					pass
				else:
					sec.setSlotNotLinked(x)
					if nim.configMode.value == "equal":
						clearLastSatRotorPosition = False
					elif nim.configMode.value == "simple":  # Simple configuration.
						print(f"[NimManager] diseqcmode: '{nim.diseqcMode.value}'.")
						if nim.diseqcMode.value == "single":  # Single configuration.
							currentCircular = False
							if nim.diseqcA.value in ("360", "560"):
								currentCircular = nim.simpleDiSEqCSetCircularLNB.value
							if nim.simpleSingleSendDiSEqC.value:
								self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcA.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.AA, diseqc13V=nim.diseqc13V.value, CircularLNB=currentCircular)
							else:
								self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcA.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.NONE, diseqcpos=diseqcParam.SENDNO, diseqc13V=nim.diseqc13V.value, CircularLNB=currentCircular)
						elif nim.diseqcMode.value == "toneburst_a_b":  # Toneburst A/B.
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcA.orbital_position, toneburstmode=diseqcParam.A, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.SENDNO, diseqc13V=nim.diseqc13V.value)
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcB.orbital_position, toneburstmode=diseqcParam.B, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.SENDNO, diseqc13V=nim.diseqc13V.value)
						elif nim.diseqcMode.value == "diseqc_a_b":  # DiSEqC A/B.
							fastDiSEqC = nim.simpleDiSEqCOnlyOnSatChange.value
							setVoltageTone = nim.simpleDiSEqCSetVoltageTone.value
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcA.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.AA, fastDiSEqC=fastDiSEqC, setVoltageTone=setVoltageTone, diseqc13V=nim.diseqc13V.value)
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcB.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.AB, fastDiSEqC=fastDiSEqC, setVoltageTone=setVoltageTone, diseqc13V=nim.diseqc13V.value)
						elif nim.diseqcMode.value == "diseqc_a_b_c_d":  # DiSEqC A/B/C/D.
							fastDiSEqC = nim.simpleDiSEqCOnlyOnSatChange.value
							setVoltageTone = nim.simpleDiSEqCSetVoltageTone.value
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcA.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.AA, fastDiSEqC=fastDiSEqC, setVoltageTone=setVoltageTone, diseqc13V=nim.diseqc13V.value)
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcB.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.AB, fastDiSEqC=fastDiSEqC, setVoltageTone=setVoltageTone, diseqc13V=nim.diseqc13V.value)
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcC.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.BA, fastDiSEqC=fastDiSEqC, setVoltageTone=setVoltageTone, diseqc13V=nim.diseqc13V.value)
							self.addLNBSimple(sec, slotid=x, orbpos=nim.diseqcD.orbital_position, toneburstmode=diseqcParam.NO, diseqcmode=diseqcParam.V1_0, diseqcpos=diseqcParam.BB, fastDiSEqC=fastDiSEqC, setVoltageTone=setVoltageTone, diseqc13V=nim.diseqc13V.value)
						elif nim.diseqcMode.value in ("positioner", "positioner_select"):  # Positioner.
							clearLastSatRotorPosition = False
							current_mode = 3
							sat = 0
							if nim.diseqcMode.value == "positioner_select":
								current_mode = 4
								sat = nim.userSatellitesList.value
							laValue = rotorParam.NORTH if nim.latitudeOrientation.value == "north" else rotorParam.SOUTH
							loValue = rotorParam.EAST if nim.longitudeOrientation.value == "east" else rotorParam.WEST
							inputPowerDelta = nim.powerThreshold.value
							useInputPower = False
							turning_speed = 0
							if nim.powerMeasurement.value and canMeasureInputPowerForNim(x, self.NimManager):
								useInputPower = True
								turn_speed_dict = {"fast": rotorParam.FAST, "slow": rotorParam.SLOW}
								if nim.turningSpeed.value in turn_speed_dict:
									turning_speed = turn_speed_dict[nim.turningSpeed.value]
								else:
									beg_time = localtime(nim.fastTurningBegin.value)
									end_time = localtime(nim.fastTurningEnd.value)
									turning_speed = ((beg_time.tm_hour + 1) * 60 + beg_time.tm_min + 1) << 16
									turning_speed |= (end_time.tm_hour + 1) * 60 + end_time.tm_min + 1
							self.addLNBSimple(
								sec,
								slotid=x,
								diseqcmode=current_mode,
								orbpos=sat,
								longitude=nim.longitude.float,
								loDirection=loValue,
								latitude=nim.latitude.float,
								laDirection=laValue,
								turningSpeed=turning_speed,
								useInputPower=useInputPower,
								inputPowerDelta=inputPowerDelta,
								diseqc13V=nim.diseqc13V.value
							)
					elif nim.configMode.value == "advanced":  # Advanced configuration.
						clearLastSatRotorPosition = not self.NimManager.getRotorSatListForNim(x, onlyFirst=True)
						self.updateAdvanced(sec, x)
				if clearLastSatRotorPosition and nim.lastsatrotorposition.value:
					nim.lastsatrotorposition.value = ""
					nim.lastsatrotorposition.save()
			if slot.canBeCompatible("DVB-T"):
				nim = slot.config.dvbt
				print(f"[NimManager] Slot: '{str(x)}' configmode: '{str(nim.configMode.value)}'.")
			if slot.canBeCompatible("DVB-C"):
				nim = slot.config.dvbc
				print(f"[NimManager] Slot: '{str(x)}' configmode: '{str(nim.configMode.value)}'.")
		for slot in nim_slots:
			if slot.frontend_id is not None:
				if slot.isMultiType():
					eDVBResourceManager.getInstance().setFrontendType(slot.slot, "dummy", False)  # To force a clear of 'm_delsys_whitelist'.
					types = slot.getMultiTypeList()
					for FeType in types.values():
						if FeType in ("DVB-S", "DVB-S2", "DVB-S2X") and config.Nims[slot.slot].dvbs.configMode.value == "nothing":
							continue
						elif FeType in ("DVB-T", "DVB-T2") and config.Nims[slot.slot].dvbt.configMode.value == "nothing":
							continue
						elif FeType in ("DVB-C", "DVB-C2") and config.Nims[slot.slot].dvbc.configMode.value == "nothing":
							continue
						elif FeType in ("ATSC") and config.Nims[slot.slot].atsc.configMode.value == "nothing":
							continue
						eDVBResourceManager.getInstance().setFrontendType(slot.slot, FeType, True)
				else:
					eDVBResourceManager.getInstance().setFrontendType(slot.slot, slot.getType())
		print("[NimManager] Sec configuration completed.")

	def updateAdvanced(self, sec, slotid):
		def setupUnicable(configManufacturer, ProductDict):
			manufacturer_name = configManufacturer.value
			manufacturer = ProductDict.get(manufacturer_name)
			if manufacturer is None:
				print(f"[NimManager] Skipping LNB '{x}': Unicable manufacturer '{manufacturer_name}' is not available.")
				return False
			product_name = manufacturer.product.value
			if product_name in (None, "None") and manufacturer.product.saved_value in manufacturer.scr:
				product_name = manufacturer.product.value = manufacturer.product.saved_value
			manufacturer_scr = manufacturer.scr
			if product_name in manufacturer_scr:
				positions = manufacturer.positions.get(product_name)
				if not positions or positions[0].value <= 0:
					print(f"[NimManager] Skipping LNB '{x}': Unicable product '{product_name}' has no valid positions.")
					return False
				manufacturer_positions_value = positions[0].value
				position_idx = (posnum - 1) % manufacturer_positions_value
				diction = manufacturer.diction[product_name].value
				positionsoffset = manufacturer.positionsoffset[product_name][0].value
				if diction != "EN50607" or ((posnum <= (positionsoffset + manufacturer_positions_value) and (posnum > positionsoffset) and x <= maxFixedLnbPositions)):  # For every allowed position.
					sec.setLNBSatCRformat(diction == "EN50607" and 1 or 0)
					sec.setLNBSatCR(manufacturer_scr[product_name].index)
					sec.setLNBSatCRvco(manufacturer.vco[product_name][manufacturer_scr[product_name].index].value * 1000)
					sec.setLNBSatCRpositions(manufacturer_positions_value)
					sec.setLNBLOFL(manufacturer.lofl[product_name][position_idx].value * 1000)
					sec.setLNBLOFH(manufacturer.lofh[product_name][position_idx].value * 1000)
					sec.setLNBThreshold(manufacturer.loft[product_name][position_idx].value * 1000)
					sec.setLNBSatCRTuningAlgo(["traditional", "reliable", "traditional_retune", "reliable_retune"].index(currLnb.unicableTuningAlgo.value))
					sec.setLNBBootupTime(0 if currLnb.powerInserter.value else manufacturer.bootuptime[product_name][0].value)
					configManufacturer.save_forced = True
					manufacturer.product.save_forced = True
					manufacturer.vco[product_name][manufacturer_scr[product_name].index].save_forced = True
					return True
				else:  # Position number out of range.
					print(f"[NimManager] Skipping LNB '{x}': The position number is out of range!")
			else:
				print(f"[NimManager] Skipping LNB '{x}': Unicable product '{product_name}' is not available for '{manufacturer_name}'.")
			return False

		advanced = config.Nims[slotid].dvbs.advanced
		try:
			if advanced.unicableconnected is not None:
				if advanced.unicableconnected.value:
					advanced.unicableconnectedTo.save_forced = True
					self.linkNIMs(sec, slotid, int(advanced.unicableconnectedTo.value))
					connto = self.getRoot(slotid, int(advanced.unicableconnectedTo.value))
					if connto not in self.linked:
						self.linked[connto] = []
					self.linked[connto].append(slotid)
				else:
					advanced.unicableconnectedTo.save_forced = False
		except Exception:
			pass
		lnbSat = {}
		for x in range(1, 72):
			lnbSat[x] = []
		for x in range(3601, 3605):  # Wildcard for all satellites (for rotor).
			lnb = int(advanced.sat[x].lnb.value)
			if lnb != 0:
				for sat in self.NimManager.satList:
					print(f"[NimManager] Add '{sat[0]}' to '{lnb}'.")
					lnbSat[lnb].append(sat[0])
		for x in range(3605, 3607):  # Wildcard for user satellites (for rotor).
			lnb = int(advanced.sat[x].lnb.value)
			if lnb != 0:
				for user_sat in self.NimManager.satList:
					if orbitalPositionInList(user_sat[0], advanced.sat[x].userSatellitesList.value):
						print(f"[NimManager] Add '{user_sat[0]}' to '{lnb}'.")
						lnbSat[lnb].append(user_sat[0])
		for x in self.NimManager.satList:
			if x[0] not in advanced.sat:  # Satellite list was reloaded, new satellites are not configured until restart.
				continue
			lnb = int(advanced.sat[x[0]].lnb.value)
			if lnb != 0:
				print(f"[NimManager] Add '{x[0]}' to '{lnb}'.")
				lnbSat[lnb].append(x[0])
		# Additional cable from an existing motorized LNB. This tuner inherits
		# the source rotor's satellite list but never sends motor commands itself.
		lnb = int(advanced.sat[3607].lnb.value)
		if lnb != 0:
			sourceSlot = config.Nims[slotid].dvbs.connectedTo.value
			rotorSatList = sourceSlot.isdigit() and self.NimManager.getRotorSatListForNim(int(sourceSlot))
			if rotorSatList:
				for satellite in rotorSatList:
					lnbSat[lnb].append(satellite[0])
			else:
				advanced.sat[3607].lnb.value = "0"
				advanced.sat[3607].lnb.save()
				if not self.NimManager.getSatListForNim(slotid):
					config.Nims[slotid].dvbs.configMode.value = "nothing"
					config.Nims[slotid].dvbs.configMode.save()
					if hasattr(advanced, "unicableconnected") and advanced.unicableconnected.value:
						advanced.unicableconnected.value = False
						advanced.unicableconnected.save()
						advanced.unicableconnectedTo.save_forced = False
					return
		for x in range(1, 72):
			if len(lnbSat[x]) > 0:
				currLnb = advanced.lnb[x]
				if sec.addLNB():
					print("[NimManager] No space left on 'm_lnbs' (max of 144 LNBs exceeded)!")
					return
				if x == maxFixedLnbPositions + MAX_LNB_WILDCARDS:
					sourceSlot = int(config.Nims[slotid].dvbs.connectedTo.value)
					sec.setLNBsatposdepends(sourceSlot)
				posnum = x if x <= maxFixedLnbPositions else 1
				if x <= maxFixedLnbPositions and currLnb.lof.value == "unicable" and currLnb.unicablePosition.value:
					posnum = currLnb.unicablePosition.value
				sec.setLNBSatCRpositionnumber(posnum if x <= maxFixedLnbPositions else 0)
				tunermask = 1 << slotid
				if slotid in self.equal:
					for slot in self.equal[slotid]:
						tunermask |= (1 << slot)
				if slotid in self.linked:
					for slot in self.linked[slotid]:
						tunermask |= (1 << slot)
				if currLnb.lof.value != "unicable":
					sec.setLNBSatCR(-1)
					sec.setLNBSatCRpin(-1)
					sec.setLNBSatCRTuningAlgo(0)
					sec.setLNBBootupTime(0)
				if currLnb.lof.value == "universal_lnb":
					sec.setLNBLOFL(9750000)
					sec.setLNBLOFH(10600000)
					sec.setLNBThreshold(11700000)
				elif currLnb.lof.value == "unicable":
					pinLnb = currLnb
					if 1 < x <= maxFixedLnbPositions and currLnb.unicableUseLnb1UserBand.value:
						try:
							pinLnb = config.Nims[slotid].dvbs.advanced.lnb[1]
						except (AttributeError, KeyError):
							pass
					pin = pinLnb.unicable_pin.value if pinLnb.unicable_use_pin.value else -1
					sec.setLNBSatCRpin(pin)
					if currLnb.unicable.value == "unicable_user":
						# TODO satpositions for satcruser.
						if currLnb.dictionuser.value == "EN50607":
							sec.setLNBSatCRformat(1)
							sec.setLNBSatCR(currLnb.satcruserEN50607.index)
							sec.setLNBSatCRvco(currLnb.satcrvcouserEN50607[currLnb.satcruserEN50607.index].value * 1000)
						else:
							sec.setLNBSatCRformat(0)
							sec.setLNBSatCR(currLnb.satcruserEN50494.index)
							sec.setLNBSatCRvco(currLnb.satcrvcouserEN50494[currLnb.satcruserEN50494.index].value * 1000)
						sec.setLNBLOFL(currLnb.lofl.value * 1000)
						sec.setLNBLOFH(currLnb.lofh.value * 1000)
						sec.setLNBThreshold(currLnb.threshold.value * 1000)
						sec.setLNBSatCRpositions(64)
						sec.setLNBBootupTime(0 if currLnb.powerInserter.value else currLnb.bootuptimeuser.value)
					elif currLnb.unicable.value == "unicable_matrix":
						self.reconstructUnicableData(currLnb.unicableMatrixManufacturer, currLnb.unicableMatrix, currLnb)
						if not setupUnicable(currLnb.unicableMatrixManufacturer, currLnb.unicableMatrix):
							continue
					elif currLnb.unicable.value == "unicable_lnb":
						self.reconstructUnicableData(currLnb.unicableLnbManufacturer, currLnb.unicableLnb, currLnb)
						if not setupUnicable(currLnb.unicableLnbManufacturer, currLnb.unicableLnb):
							continue
				elif currLnb.lof.value == "c_band":
					sec.setLNBLOFL(5150000)
					sec.setLNBLOFH(5150000)
					sec.setLNBThreshold(5150000)
				elif currLnb.lof.value == "user_defined":
					sec.setLNBLOFL(currLnb.lofl.value * 1000)
					sec.setLNBLOFH(currLnb.lofh.value * 1000)
					sec.setLNBThreshold(currLnb.threshold.value * 1000)
				elif currLnb.lof.value == "circular_lnb":
					sec.setLNBLOFL(10750000)
					sec.setLNBLOFH(10750000)
					sec.setLNBThreshold(10750000)
				elif currLnb.lof.value == "ka_sat":
					sec.setLNBLOFL(21200000)
					sec.setLNBLOFH(21200000)
					sec.setLNBThreshold(21200000)
				sec.setLNBIncreasedVoltage(True if currLnb.increased_voltage.value else False)
				dm = currLnb.diseqcMode.value
				if self.NimManager.nim_slots[slotid].isFBCLink() and dm == "1_2":
					dm = "none"
				match dm:
					case "none":
						sec.setDiSEqCMode(diseqcParam.NONE)
					case "1_0":
						sec.setDiSEqCMode(diseqcParam.V1_0)
					case "1_1":
						sec.setDiSEqCMode(diseqcParam.V1_1)
					case "1_2":
						sec.setDiSEqCMode(diseqcParam.V1_2)
						if slotid in self.satposdepends:
							for slot in self.satposdepends[slotid]:
								tunermask |= (1 << slot)
				if dm != "none":
					match currLnb.toneburst.value:
						case "none":
							sec.setToneburst(diseqcParam.NO)
						case "A":
							sec.setToneburst(diseqcParam.A)
						case "B":
							sec.setToneburst(diseqcParam.B)
					# Committed DiSEqC command.
					cdc = currLnb.commitedDiseqcCommand.value
					c = {
						"none": diseqcParam.SENDNO,
						"AA": diseqcParam.AA,
						"AB": diseqcParam.AB,
						"BA": diseqcParam.BA,
						"BB": diseqcParam.BB
					}
					sec.setCommittedCommand(c[cdc] if cdc in c else int(cdc))
					if isPolarizationDependentDiseqc(currLnb):
						sec.setCommittedCommandByPolarization(c[currLnb.diseqcPortHorizontal.value], c[currLnb.diseqcPortVertical.value])
					sec.setFastDiSEqC(currLnb.fastDiseqc.value)
					sec.setSeqRepeat(currLnb.sequenceRepeat.value)
					if currLnb.diseqcMode.value == "1_0":
						currCO = currLnb.commandOrder1_0.value
						sec.setRepeats(0)
					else:
						currCO = currLnb.commandOrder.value
						udc = int(currLnb.uncommittedDiseqcCommand.value)
						sec.setUncommittedCommand((0xF0 | (udc - 1)) if udc > 0 else 0)
						sec.setRepeats({
							"none": 0,
							"one": 1,
							"two": 2,
							"three": 3
						}[currLnb.diseqcRepeats.value])
					# setCommandOrder = False
					#
					# 0 "committed, toneburst",
					# 1 "toneburst, committed",
					# 2 "committed, uncommitted, toneburst",
					# 3 "toneburst, committed, uncommitted",
					# 4 "uncommitted, committed, toneburst"
					# 5 "toneburst, uncommitted, commmitted"
					order_map = {"ct": 0, "tc": 1, "cut": 2, "tcu": 3, "uct": 4, "tuc": 5}
					sec.setCommandOrder(order_map[currCO])
				if dm == "1_2":
					latitude = currLnb.latitude.float if isinstance(currLnb.latitude, ConfigFloat) else 50.767
					sec.setLatitude(latitude)
					longitude = currLnb.longitude.float if isinstance(currLnb.longitude, ConfigFloat) else 5.1
					sec.setLongitude(longitude)
					sec.setLaDirection(rotorParam.NORTH if currLnb.latitudeOrientation.value == "north" else rotorParam.SOUTH)
					sec.setLoDirection(rotorParam.EAST if currLnb.longitudeOrientation.value == "east" else rotorParam.WEST)
					if currLnb.powerMeasurement.value and canMeasureInputPowerForNim(slotid, self.NimManager):
						sec.setUseInputpower(True)
						sec.setInputpowerDelta(currLnb.powerThreshold.value)
						turn_speed_dict = {"fast": rotorParam.FAST, "slow": rotorParam.SLOW}
						if currLnb.turningSpeed.value in turn_speed_dict:
							turning_speed = turn_speed_dict[currLnb.turningSpeed.value]
						else:
							beg_time = localtime(currLnb.fastTurningBegin.value)
							end_time = localtime(currLnb.fastTurningEnd.value)
							turning_speed = ((beg_time.tm_hour + 1) * 60 + beg_time.tm_min + 1) << 16
							turning_speed |= (end_time.tm_hour + 1) * 60 + end_time.tm_min + 1
						sec.setRotorTurningSpeed(turning_speed)
					else:
						sec.setUseInputpower(False)
				sec.setLNBSlotMask(tunermask)
				sec.setLNBPrio(int(currLnb.prio.value))
				# Finally add the orbital positions.
				for y in lnbSat[x]:
					self.addSatellite(sec, y)
					satpos = 3606 - (70 - x) if x > maxFixedLnbPositions else y
					currSat = advanced.sat[satpos]
					match currSat.voltage.value:
						case "polarization":
							sec.setVoltageMode(switchParam.HV_13 if config.Nims[slotid].dvbs.diseqc13V.value else switchParam.HV)
						case "13V":
							sec.setVoltageMode(switchParam._14V)  # NoInspection PyProtectedMember.
						case "18V":
							sec.setVoltageMode(switchParam._18V)  # NoInspection PyProtectedMember.
					match currSat.tonemode.value:
						case "band":
							sec.setToneMode(switchParam.HILO)
						case "on":
							sec.setToneMode(switchParam.ON)
						case "off":
							sec.setToneMode(switchParam.OFF)
					sec.setRotorPosNum(currSat.rotorposition.value if not currSat.usals.value and x <= maxFixedLnbPositions else 0)

	def reconstructUnicableData(self, configManufacturer, ProductDict, currLnb):
		val = currLnb.content.stored_values
		if currLnb.unicable.value == "unicable_lnb":
			ManufacturerName = val.get("unicableLnbManufacturer", "none")
			SDict = val.get("unicableLnb", None)
		elif currLnb.unicable.value == "unicable_matrix":
			ManufacturerName = val.get("unicableMatrixManufacturer", "none")
			SDict = val.get("unicableMatrix", None)
		else:
			return
		# print(f"[NimManager] reconstructUnicableData: SDict {SDict}.")
		if SDict is None:
			return
		print(f"[NimManager] reconstructUnicableData: ManufacturerName '{ManufacturerName}'.")
		PDict = SDict.get(ManufacturerName, None)  # Dictionary contained last stored device data.
		if PDict is None:
			return
		PN = PDict.get("product", None)  # Product name.
		if PN is None:
			return
		if ManufacturerName in ProductDict:  # Manufacturer is listed, use its ConfigSubsection.
			tmp = ProductDict[ManufacturerName]
			if PN in tmp.product.choices.choices:
				return
		else:  # If manufacturer not in list, then generate new ConfigSubsection.
			print(f"[NimManager] reconstructUnicableData: Manufacturer '{ManufacturerName}' not in 'unicable.xml'.")
			tmp = ConfigSubsection()
			tmp.scr = ConfigSubDict()
			tmp.vco = ConfigSubDict()
			tmp.lofl = ConfigSubDict()
			tmp.lofh = ConfigSubDict()
			tmp.loft = ConfigSubDict()
			tmp.bootuptime = ConfigSubDict()
			tmp.diction = ConfigSubDict()
			tmp.product = ConfigSelection(choices=[], default=None)
			tmp.positions = ConfigSubDict()
			tmp.positionsoffset = ConfigSubDict()
		if PN not in tmp.product.choices.choices:
			print(f"[NimManager] reconstructUnicableData: Product '{PN}' not in 'unicable.xml'.")
			scrlist = []
			SatCR = int(PDict.get("scr", {PN: 1}).get(PN, 1)) - 1
			vco = int(PDict.get("vco", {PN: 0}).get(PN, 0).get(str(SatCR), 1))
			positionslist = [1, (9750, 10600, 11700)]  # Adenin_todo.
			positions = int(positionslist[0])
			tmp.positions[PN] = ConfigSubList()
			tmp.positions[PN].append(ConfigInteger(default=positions, limits=(positions, positions)))
			tmp.bootuptime[PN] = ConfigSubList()
			tmp.bootuptime[PN].append(ConfigInteger(default=0, limits=(0, 0)))
			positionsoffsetlist = [0, ]  # Adenin_todo.
			positionsoffset = int(positionsoffsetlist[0])
			tmp.positionsoffset[PN] = ConfigSubList()
			tmp.positionsoffset[PN].append(ConfigInteger(default=positionsoffset, limits=(positionsoffset, positionsoffset)))
			tmp.vco[PN] = ConfigSubList()
			for cnt in range(0, SatCR + 1):
				vcofreq = (cnt == SatCR) and vco or 0  # Equivalent to vcofreq = (cnt == SatCR) ? vco : 0.
				usage = f" {_("not used")}" if vcofreq == 0 else ""
				scrlist.append((f"{cnt + 1}", f"SCR {cnt + 1}{usage}"))
				print(f"[NimManager] vcofreq = '{vcofreq}'.")
				tmp.vco[PN].append(ConfigInteger(default=vcofreq, limits=(vcofreq, vcofreq)))
			tmp.scr[PN] = ConfigSelection(choices=scrlist, default=scrlist[SatCR][0])
			tmp.lofl[PN] = ConfigSubList()
			tmp.lofh[PN] = ConfigSubList()
			tmp.loft[PN] = ConfigSubList()
			for cnt in range(1, positions + 1):
				lofl = int(positionslist[cnt][0])
				lofh = int(positionslist[cnt][1])
				loft = int(positionslist[cnt][2])
				tmp.lofl[PN].append(ConfigInteger(default=lofl, limits=(lofl, lofl)))
				tmp.lofh[PN].append(ConfigInteger(default=lofh, limits=(lofh, lofh)))
				tmp.loft[PN].append(ConfigInteger(default=loft, limits=(loft, loft)))
			dictionlist = [("EN50494", "Unicable(EN50494)")]  # Adenin_todo.
			tmp.diction[PN] = ConfigSelection(choices=dictionlist, default=dictionlist[0][0])
			tmp.product.choices.choices.append(PN)
			tmp.product.choices.default = PN
			tmp.scr[PN].save_forced = True
			tmp.scr.save_forced = True
			tmp.vco.save_forced = True
			tmp.product.save_forced = True
			ProductDict[ManufacturerName] = tmp
		if ManufacturerName not in configManufacturer.choices.choices:  # Check if name in choices list.
			configManufacturer.choices.choices.append(ManufacturerName)  # Add name to choices list.


class NIM:
	def __init__(self, slot, nimtype, description, has_outputs=True, internally_connectable=None, multi_type=None, frontend_id=None, i2c=None, is_empty=False, input_name=None, supports_blind_scan=False, is_fbc=None, number_of_slots=0):
		if not multi_type:
			multi_type = {}
		self.slot = slot
		if nimtype not in ("DVB-S", "DVB-C", "DVB-T", "DVB-S2", "DVB-S2X", "DVB-T2", "DVB-C2", "ATSC", None):
			print(f"[NimManager] Warning: Unknown NIM type '{nimtype}' will not be used!")
			nimtype = None
		self.type = nimtype
		self.description = description
		self.number_of_slots = number_of_slots
		self.has_outputs = has_outputs
		self.internally_connectable = internally_connectable
		self.multi_type = multi_type
		self.supports_blind_scan = supports_blind_scan
		self.i2c = i2c
		self.frontend_id = frontend_id
		self.__is_empty = is_empty
		self.is_fbc = is_fbc or (0, 0, 0)
		self.input_name = input_name
		self.sharedSatInput = -1
		self.sharedCTInput = -1
		self.inputGroupSlots = ()
		self.compatible = {
			None: (None,),
			"DVB-S": ("DVB-S", None),
			"DVB-C": ("DVB-C", None),
			"DVB-T": ("DVB-T", None),
			"DVB-S2": ("DVB-S", "DVB-S2", None),
			"DVB-S2X": ("DVB-S", "DVB-S2", "DVB-S2X", None),
			"DVB-C2": ("DVB-C", "DVB-C2", None),
			"DVB-T2": ("DVB-T", "DVB-T2", None),
			"ATSC": ("ATSC", None),
		}

	def isCompatible(self, what):
		return what in self.compatible[self.getType()] if self.isSupported() else False

	def canBeCompatible(self, what):
		if not self.isSupported():
			print(f"[NimManager] Item '{what}' is not supported.")
			return False
		if self.isMultiType():
			# print(f"[NimManager] adenin: '{self.slot}' is multitype.")
			for _type in list(self.multi_type.values()):
				if what in self.compatible[_type]:
					return True
		elif what in self.compatible[self.getType()]:
			# print(f"[NimManager] adenin: '{self.slot}' is NOT multitype.")
			return True
		return False

	def getType(self):
		try:
			if self.isMultiType():
				_type = self.multi_type[self.config.multiType.value]
				return _type
		except Exception:
			pass
		return self.type

	def connectableTo(self):
		return {
			"DVB-S": ("DVB-S", "DVB-S2"),
			"DVB-C": ("DVB-C", "DVB-C2"),
			"DVB-T": ("DVB-T", "DVB-T2"),
			"DVB-S2": ("DVB-S", "DVB-S2"),
			"DVB-S2X": ("DVB-S", "DVB-S2", "DVB-S2X"),
			"DVB-C2": ("DVB-C", "DVB-C2"),
			"DVB-T2": ("DVB-T", "DVB-T2"),
			"ATSC": "ATSC",
		}[self.getType()]

	def getSlotInputName(self):
		name = self.input_name
		if name is None:
			name = chr(ord("A") + self.slot)
		return name

	slot_input_name = property(getSlotInputName)

	# Get a friendly description for a slot name.
	# We name them "Tuner A/B/C/...", because that's what's usually written
	# on the back of the device. For DM7080HD "Tuner A1/A2/B/C/...".
	#
	def getSlotName(self, slot=None):
		return "%s%s" % (_("Tuner "), self.getSlotID(slot) if slot else self.getSlotInputName())

	slot_name = property(getSlotName)

	def getSlotID(self, slot=None):
		return chr(ord("A") + (slot if slot is not None else self.slot))

	def getI2C(self):
		return self.i2c

	def hasOutputs(self):
		return self.has_outputs

	def internallyConnectableTo(self):
		return self.internally_connectable

	def getInputDescription(self):
		if self.sharedSatInput >= 0:
			return _("Two tuners share one SAT input and one C/T input. Reception types switch automatically. Use compatible SAT settings and separate Unicable User Bands. Cable and terrestrial reception cannot run together.")
		if self.sharedCTInput >= 0:
			return _("Two tuners, two SAT sockets, one shared C/T socket. Two frequencies of the same reception type can run together. Cable and terrestrial cannot run together.")
		return ""

	def setInternalLink(self):
		if self.internally_connectable is not None:
			print(f"[NimManager] Setting internal link on frontend id '{self.frontend_id}'.")
			fileWriteLine(f"/proc/stb/frontend/{self.frontend_id}/rf_switch", "internal", source=MODULE_NAME)

	def removeInternalLink(self):
		if self.internally_connectable is not None:
			print(f"[NimManager] Removing internal link on frontend id '{self.frontend_id}'.")
			fileWriteLine(f"/proc/stb/frontend/{self.frontend_id}/rf_switch", "external", source=MODULE_NAME)

	def isMultiType(self):
		return len(self.multi_type) > 0

	def isEmpty(self):
		return self.__is_empty

	def isSupported(self):
		return (self.frontend_id is not None) or self.__is_empty  # Empty tuners are supported!

	def isMultistream(self):
		multistream = (self.frontend_id is not None) and eDVBResourceManager.getInstance().frontendIsMultistream(self.frontend_id) or False
		# Hack due to poor support for VTUNER_SET_FE_INFO.
		# When vtuner does not accept fe_info we have to fall back to detection using tuner name.
		# More tuner names will be added when confirmed as multi-stream (FE_CAN_MULTISTREAM).
		if not multistream and "TBS" in self.description:
			multistream = True
		return multistream

	def isT2MI(self):
		return exists(f"/proc/stb/frontend/{self.frontend_id}/t2mi")

	def supportsBlindScan(self):
		return self.supports_blind_scan

	def getMultiTypeList(self):
		return self.multi_type  # Returns dictionary {<slotid>: <type>}.

	def isFBCTuner(self):
		return self.is_fbc[0] != 0

	def isFBCRoot(self):
		return self.is_fbc[0] == 1

	def isFBCLink(self):
		return self.is_fbc[0] == 2

	def isNotFirstFBCTuner(self):
		return self.is_fbc[0] != 0 and self.is_fbc[1] != 1

	def isFBCFirstRoot(self):
		return self.is_fbc[0] == 1 and self.is_fbc[1] == 1

	def getFBCNum(self):
		return self.is_fbc[1]

	slot_id = property(getSlotID)

	def getFriendlyType(self):
		return {
			"DVB-S": "DVB-S",
			"DVB-T": "DVB-T",
			"DVB-C": "DVB-C",
			"DVB-S2": "DVB-S2",
			"DVB-S2X": "DVB-S2X",
			"DVB-T2": "DVB-T2",
			"DVB-C2": "DVB-C2",
			"ATSC": "ATSC",
			None: _("empty")
		}[self.getType()]

	friendly_type = property(getFriendlyType)

	def getFullDescription(self):
		return self.empty and _("(empty)") or "%s (%s)" % (self.description, self.isSupported() and self.friendly_type or _("not supported"))

	def getFriendlyFullDescription(self):
		nim_text = self.slot_name + ": "
		if self.empty:
			nim_text += _("(empty)")
		elif not self.isSupported():
			nim_text += f"{self.description} ({_("not supported")})"
		else:
			nim_text += self.description if self.isMultiType() else f"{self.description} ({self.friendly_type})"
		return nim_text

	def getFriendlyFullDescriptionCompressed(self):
		if self.isFBCTuner():
			return "%s-%s: %s" % (self.getSlotName(), self.getSlotID(self.slot + 7), self.getFullDescription())
		# Compress by combining dual tuners by checking if the next tuner has a RF switch.
		elif self.frontend_id is not None and self.number_of_slots > self.frontend_id + 1 and access("/proc/stb/frontend/%d/rf_switch" % (self.frontend_id + 1), F_OK):
			return "%s-%s: %s" % (self.slot_name, self.getSlotID(self.slot + 1), self.getFullDescription())
		return self.getFriendlyFullDescription()

	def isFBCLinkEnabled(self):
		if self.isFBCLink():
			for slot in [slot for slot in nimManager.nim_slots if slot.isFBCRoot() and slot.is_fbc[2] == self.is_fbc[2]]:
				if self.getType() == "DVB-C":
					if config.Nims[slot.slot].dvbc.configMode.value != "nothing":
						return True
				elif config.Nims[slot.slot].dvbs.configMode.value != "nothing":
					return True
		return False

	def getFBCRootConfig(self, nim_slots):
		for slot in [slot for slot in nim_slots if slot.isFBCRoot() and slot.is_fbc[2] == self.is_fbc[2]]:
			return config.Nims[slot.slot].dvbc if self.getType() == "DVB-C" else config.Nims[slot.slot].dvbs
		return None

	def getFBCRootId(self, nim_slots):
		for slot in [slot for slot in nim_slots if slot.isFBCRoot() and slot.is_fbc[2] == self.is_fbc[2]]:
			return slot.slot
		return None

	def isEnabled(self):
		return False if not self.isSupported() or self.empty else (
			(self.canBeCompatible("DVB-S") and (self.config_mode_dvbs != "nothing" or self.isFBCLinkEnabled())) or
			(self.canBeCompatible("DVB-C") and self.config_mode_dvbc != "nothing") or
			(self.canBeCompatible("DVB-T") and self.config_mode_dvbt != "nothing") or
			(self.canBeCompatible("ATSC") and self.config_mode_atsc != "nothing")
		)

	friendly_full_description = property(getFriendlyFullDescription)
	friendly_full_description_compressed = property(getFriendlyFullDescriptionCompressed)
	config_mode_dvbs = property(lambda self: config.Nims[self.slot].dvbs.configMode.value)
	config_mode_dvbt = property(lambda self: config.Nims[self.slot].dvbt.configMode.value)
	config_mode_dvbc = property(lambda self: config.Nims[self.slot].dvbc.configMode.value)
	config_mode_atsc = property(lambda self: config.Nims[self.slot].atsc.configMode.value)
	config = property(lambda self: config.Nims[self.slot])
	empty = property(lambda self: self.getType() is None)
	enabled = property(isEnabled)


class NimManager:
	def __init__(self):
		sec = secClass.getInstance()
		global maxFixedLnbPositions
		maxFixedLnbPositions = sec.getMaxFixedLnbPositions()
		self.satList = []
		self.satelliteConfigWarnings = set()
		self.cablesList = []
		self.terrestrialsList = []
		self.atscList = []
		self.firstRun = True
		self.enumerateNIMs()
		self.readTransponders()
		InitNimManager(self)  # Initialize configuration.
		self.firstRun = False

	def getConfiguredSats(self):
		return self.sec.getConfiguredSats()

	def getTransponders(self, pos):
		return self.transponders[pos] if pos in self.transponders else []

	def getTranspondersCable(self, nim):
		nimConfig = config.Nims[nim].dvbc
		return self.transponderscable[self.cablesList[nimConfig.scan_provider.index][0]] if nimConfig.configMode.value != "nothing" and nimConfig.scan_type.value == "provider" else []

	def getTranspondersTerrestrial(self, region):
		return self.transpondersterrestrial[region]

	def getTranspondersATSC(self, nim):
		nimConfig = config.Nims[nim].atsc
		return self.transpondersatsc[self.atscList[nimConfig.atsc.index][0]] if nimConfig.configMode.value != "nothing" else []

	def getCablesList(self):
		return self.cablesList

	def getCablesCountrycodeList(self):
		countryCodes = []
		for cable in self.cablesList:
			if cable[2] and cable[2] not in countryCodes:
				countryCodes.append(cable[2])
		return countryCodes

	def getCablesByCountrycode(self, countrycode):
		return [x for x in self.cablesList if x[2] == countrycode] if countrycode else []

	def getCableDescription(self, nim):
		return self.cablesList[config.Nims[nim].dvbc.scan_provider.index][0]

	def getCableFlags(self, nim):
		return self.cablesList[config.Nims[nim].dvbc.scan_provider.index][1]

	def getCableCountrycode(self, nim):
		return self.cablesList and self.cablesList[config.Nims[nim].dvbc.scan_provider.index][2] or None

	def getTerrestrialsList(self):
		return self.terrestrialsList

	def getTerrestrialsCountrycodeList(self):
		countryCodes = []
		for terrestrial in self.terrestrialsList:
			if terrestrial[2] and terrestrial[2] not in countryCodes:
				countryCodes.append(terrestrial[2])
		return countryCodes

	def getTerrestrialsByCountrycode(self, countrycode):
		return [x for x in self.terrestrialsList if x[2] == countrycode] if countrycode else []

	def getTerrestrialDescription(self, nim):
		return self.terrestrialsList[config.Nims[nim].dvbt.terrestrial.index][0]

	def getATSCDescription(self, nim):
		return self.atscList[config.Nims[nim].atsc.atsc.index][0]

	def getTerrestrialFlags(self, nim):
		return self.terrestrialsList[config.Nims[nim].dvbt.terrestrial.index][1]

	def getTerrestrialCountrycode(self, nim):
		return self.terrestrialsList and self.terrestrialsList[config.Nims[nim].dvbt.terrestrial.index][2] or None

	def getATSCFlags(self, nim):
		return self.atscList[config.Nims[nim].atsc.atsc.index][1]

	def getSatDescription(self, pos):
		return self.satellites[pos]

	def sortFunc(self, x):
		orbpos = x[0]
		return orbpos - 3600 if orbpos > 1800 else orbpos + 1800

	def readTransponders(self):
		def emergencyAid():
			if not exists("/etc/enigma2/lamedb"):
				print("[NimManager] File '/etc/enigma2/lamedb' not found.")
				return None
			lamedb = fileReadLines("/etc/enigma2/lamedb", default=[""], source=MODULE_NAME)
			if lamedb[0].find("/3/") != -1:
				version = 3
			elif lamedb[0].find("/4/") != -1:
				version = 4
			else:
				print(f"[NimManager] Unknown lamedb version '{lamedb[0]}'.")
				return False
			print(f"[NimManager] Import version '{version}'.")
			collect = False
			transponders = []
			tp = []
			for line in lamedb:
				if line == "transponders":
					collect = True
					continue
				if line == "end":
					break
				if collect:
					data = line.strip().split(":")
					if data[0] == "/":
						transponders.append(tp)
						tp = []
					else:
						tp.append(data)
			t1 = (
				"namespace",
				"tsid",
				"onid"
			)
			t2_sv3 = (
				"frequency",
				"symbol_rate",
				"polarization",
				"fec_inner",
				"position",
				"inversion",
				"system",
				"modulation",
				"rolloff",
				"pilot",
			)
			t2_sv4 = (
				"frequency",
				"symbol_rate",
				"polarization",
				"fec_inner",
				"position",
				"inversion",
				"flags",
				"system",
				"modulation",
				"rolloff",
				"pilot"
			)
			tplist = []
			for transponder in transponders:
				tp = {}
				if len(transponder[0]) > len(t1):
					continue
				freq = transponder[1][0].split()
				if len(freq) != 2:
					continue
				transponder[1][0] = freq[1]
				match freq[0]:
					case "c" | "C":
						print("[NimManager] DVB-C.")
						continue
					case "s" | "S":
						if ((version == 3) and len(transponder[1]) > len(t2_sv3)) or ((version == 4) and len(transponder[1]) > len(t2_sv4)):
							continue
						for y in range(0, len(transponder[0])):
							tp.update({t1[y]: transponder[0][y]})
						for y in range(0, len(transponder[1])):
							if version == 3:
								tp.update({t2_sv3[y]: transponder[1][y]})
							elif version == 4:
								tp.update({t2_sv4[y]: transponder[1][y]})
						if ((int(tp.get("namespace"), 16) >> 16) & 0xFFF) != int(tp.get("position")):
							print(f"[NimManager] Namespace '{tp.get("namespace")}' and position '{tp.get("position")}' are not identical.")
							continue
						if version >= 4:
							tp.update({"supposition": ((int(tp.get("namespace", "0"), 16) >> 24) & 0x0F)})
					case "t" | "T":
						print("[NimManager] DVB-T.")
						continue
				tplist.append(tp)
			satDict = {}
			for tp in tplist:
				freq = int(tp.get("frequency", 0))
				if freq:
					tmp_sat = satDict.get(int(tp.get("position")), {})
					tmp_tp = self.transponders.get(int(tp.get("position")), [])
					sat_pos = int(tp.get("position"))
					fake_sat_pos = int(tp.get("position"))
					if sat_pos > 1800:
						sat_pos -= 1800
						ori = "W"
					else:
						ori = "E"
					if freq >= 10000000 and freq <= 13000000:
						fake_sat_pos = sat_pos
						tmp_sat.update({"name": "%3.1f%c Ku-band satellite" % (sat_pos / 10.0, ori)})
						# tmp_sat.update({"band":"Ku"})
					if freq >= 3000000 and freq <= 4000000:
						fake_sat_pos = sat_pos + 1
						tmp_sat.update({"name": "%3.1f%c C-band satellite" % (sat_pos / 10.0, ori)})
						# tmp_sat.update({"band":"C"})
					if freq >= 17000000 and freq <= 23000000:
						fake_sat_pos = sat_pos + 2
						tmp_sat.update({"name": "%3.1f%c Ka-band satellite" % (sat_pos / 10.0, ori)})
						# tmp_sat.update({"band":"Ka"})
					tmp_tp.append((
						0,  # ?
						int(tp.get("frequency", 0)),
						int(tp.get("symbol_rate", 0)),
						int(tp.get("polarization", 0)),
						int(tp.get("fec_inner", 0)),
						int(tp.get("system", 0)),
						int(tp.get("modulation", 0)),
						int(tp.get("inversion", 0)),
						int(tp.get("rolloff", 0)),
						int(tp.get("pilot", 0)),
						-1,  # tsid  -1 -> any tsid are valid.
						-1  # onid  -1 -> any tsid are valid.
					))
					tmp_sat.update({"flags": int(tp.get("flags"))})
					satDict.update({fake_sat_pos: tmp_sat})
					self.transponders.update({fake_sat_pos: tmp_tp})
			for sat_pos in satDict:
				self.satellites.update({sat_pos: satDict.get(sat_pos).get("name")})
				self.satList.append((sat_pos, satDict.get(sat_pos).get("name"), satDict.get(sat_pos).get("flags")))
			return True

		self.satList.clear()
		self.cablesList.clear()
		self.terrestrialsList.clear()
		self.atscList.clear()
		self.satellites = {}
		self.transponders = {}
		self.transponderscable = {}
		self.transpondersterrestrial = {}
		self.transpondersatsc = {}
		db = eDVBDB.getInstance()
		try:
			for slot in self.nim_slots:
				if slot.frontend_id is not None:
					frontendIndex = slot.frontend_id if self.firstRun else slot.slot
					types = [x for x in ("DVB-C", "DVB-T", "DVB-T2", "DVB-S", "DVB-S2", "DVB-S2X", "ATSC") if eDVBResourceManager.getInstance().frontendIsCompatible(frontendIndex, x)]
					if "DVB-T2" in types:  # DVB-T2 implies DVB-T support.
						types.remove("DVB-T")
					if "DVB-S2" in types:  # DVB-S2 implies DVB-S support.
						types.remove("DVB-S")
					if len(types) > 1:
						slot.multi_type = {}
						for tunertype in types:
							slot.multi_type[str(types.index(tunertype))] = tunertype
		except Exception:
			pass
		if self.hasNimType("DVB-S"):
			print("[NimManager] Reading 'satellites.xml'.")
			if db.readSatellites(self.satList, self.satellites, self.transponders):
				self.satList.sort()  # sort by orbpos
			else:  # File 'satellites.xml' not found or corrupted.
				from Tools import Notifications
				from Screens.MessageBox import MessageBox
				Notifications.AddPopup(_("satellites.xml not found or corrupted!\nIt is possible to watch TV,\nbut it's not possible to search for new TV channels\nor to configure tuner settings"), type=MessageBox.TYPE_ERROR, timeout=0, id="SatellitesLoadFailed")
				if not emergencyAid():
					Notifications.AddPopup(_("restoring satellites.xml not possible!"), type=MessageBox.TYPE_ERROR, timeout=0, id="SatellitesLoadFailed")
					return
		if self.hasNimType("DVB-C") or self.hasNimType("DVB-T") or self.hasNimType("DVB-T2"):
			print("[NimManager] Reading 'cables.xml'.")
			db.readCables(self.cablesList, self.transponderscable)
			print("[NimManager] Reading 'terrestrial.xml'.")
			db.readTerrestrials(self.terrestrialsList, self.transpondersterrestrial)
		if self.hasNimType("ATSC"):
			print("[NimManager] Reading 'atsc.xml'.")
			db.readATSC(self.atscList, self.transpondersatsc)

	def enumerateNIMs(self):
		# Enum available NIMs. This is currently very dreambox-centric and uses the /proc/bus/nim_sockets interface.
		# The result will be stored into nim_slots.
		# The content of /proc/bus/nim_sockets looks like:
		# NIM Socket 0:
		#          Type: DVB-S
		#          Name: BCM4501 DVB-S2 NIM (internal)
		# NIM Socket 1:
		#          Type: DVB-S
		#          Name: BCM4501 DVB-S2 NIM (internal)
		# NIM Socket 2:
		#          Type: DVB-T
		#          Name: Philips TU1216
		# NIM Socket 3:
		#          Type: DVB-S
		#          Name: Alps BSBE1 702A
		#
		# Type will be either "DVB-S", "DVB-S2", "DVB-S2X", "DVB-T", "DVB-C" or None.
		#
		# 'nim_slots' is an array which has exactly one entry for each slot, even for empty ones.
		self.nim_slots = []
		try:
			nimfile = open("/proc/bus/nim_sockets")
		except OSError:
			return
		current_slot = None
		entries = {}
		for line in nimfile:
			if not line:
				break
			line = line.strip()
			if line.startswith("NIM Socket"):
				parts = line.split(" ")
				current_slot = int(parts[2][:-1])
				entries[current_slot] = {}
			elif line.startswith("Type:"):
				entries[current_slot]["type"] = str(line[6:])
				entries[current_slot]["isempty"] = False
			elif line.strip().startswith("Input_Name:"):
				entries[current_slot]["input_name"] = str(line.strip()[12:])
			elif line.startswith("Name:"):
				entries[current_slot]["name"] = str(line[6:])
				entries[current_slot]["isempty"] = False
			elif line.startswith("Has_Outputs:"):
				entries[current_slot]["has_outputs"] = (str(line[len("Has_Outputs:") + 1:]) == "yes")
			elif line.startswith("Internally_Connectable:"):
				entries[current_slot]["internally_connectable"] = int(line[len("Internally_Connectable:") + 1:])
			elif line.startswith("Supports_Blind_Scan:"):
				entries[current_slot]["supports_blind_scan"] = (str(line[len("Supports_Blind_Scan:") + 1:]) == "yes")
			elif line.startswith("Frontend_Device:"):
				frontend_device = int(line[len("Frontend_Device:") + 1:])
				entries[current_slot]["frontend_device"] = frontend_device
			elif line.startswith("Mode"):
				# Mode 0: DVB-C
				# Mode 1: DVB-T
				# "Mode 1: DVB-T" -> ["Mode 1", "DVB-T"]
				split = line.split(":")
				split[1] = split[1].replace(" ", "")
				split2 = split[0].split(" ")
				modes = entries[current_slot].get("multi_type", {})
				modes[split2[1]] = split[1]
				entries[current_slot]["multi_type"] = modes
			elif line.startswith("I2C_Device:"):
				entries[current_slot]["i2c"] = int(line[len("I2C_Device:") + 1:])
			elif line.startswith("empty"):
				entries[current_slot]["type"] = None
				entries[current_slot]["name"] = _("N/A")
				entries[current_slot]["isempty"] = True
		nimfile.close()
		# The tuner configuration is created once from the slots present during
		# Enigma2 startup.  A VTUNER may finish registering later, but Enigma2
		# does not support adding a new tuner configuration at runtime.  Keep
		# updates to already known (including previously empty) slots, and defer
		# completely new slot indexes until the next GUI restart.
		try:
			configured_slots = len(config.Nims)
		except AttributeError:
			configured_slots = None
		if configured_slots is not None:
			late_slots = sorted(slot_id for slot_id in entries if slot_id >= configured_slots)
			if late_slots:
				print(f"[NimManager] New NIM slot(s) '{late_slots}' detected after tuner configuration initialization; a GUI restart is required before they can be used.")
				entries = {slot_id: entry for slot_id, entry in entries.items() if slot_id < configured_slots}
		self.number_of_slots = len(list(entries.keys()))
		fbc_number = 0
		fbc_tuner = 1
		HasFBCtuner = [
			"Vuplus DVB-C NIM(BCM3158)",
			"Vuplus DVB-C NIM(BCM3148)",
			"Vuplus DVB-S NIM(7376 FBC)",
			"Vuplus DVB-S NIM(45308X FBC)",
			"Vuplus DVB-S NIM(45208 FBC)",
			"DVB-S2 NIM(45208 FBC)",
			"DVB-S2X NIM(45308X FBC)",
			"DVB-S2 NIM(45308 FBC)",
			"DVB-C NIM(3128 FBC)",
			"BCM45208",
			"BCM45308X",
			"BCM45308X FBC",
			"BCM3158"
		]
		for id, entry in entries.items():
			if not ("name" in entry and "type" in entry):
				entry["name"] = _("N/A")
				entry["type"] = None
			if "i2c" not in entry:
				entry["i2c"] = None
			if "has_outputs" not in entry:
				entry["has_outputs"] = True  # "Has_Outputs: yes" not in /proc/bus/nim_sockets NIM, but the physical loopthrough exist.

			if "frontend_device" in entry:
				if "internally_connectable" not in entry:
					# Frontend IDs can differ from slot IDs when a preceding socket is empty.
					previousFrontend = entry["frontend_device"] - 1
					entry["internally_connectable"] = None
					if exists(join("/proc/stb/frontend", str(entry["frontend_device"]), "rf_switch")):
						if BoxInfo.getItem("machinebuild") == "vusolo2":
							entry["internally_connectable"] = previousFrontend  # Preserve the Solo2's reversed A-to-B link.
						elif id > 0:
							entry["internally_connectable"] = next((x for x in entries if entries[x].get("frontend_device") == previousFrontend), None)
			else:
				entry["frontend_device"] = entry["internally_connectable"] = None
			if "multi_type" not in entry:
				if entry["name"] == "DVB-T2/C USB-Stick":  # Workaround for DVBSky hybrid USB stick.
					entry["multi_type"] = {"0": "DVB-T", "1": "DVB-C"}
				else:
					entry["multi_type"] = {}
			if "input_name" not in entry:
				entry["input_name"] = chr(ord("A") + id)
			if "supports_blind_scan" not in entry:
				entry["supports_blind_scan"] = False
			entry["fbc"] = [0, 0, 0]  # Not FBC.
			if entry["name"] and ("fbc" in entry["name"].lower() or (("45308X" in entry["name"].upper() or "45208" in entry["name"].upper() or "BCM3158" in entry["name"].upper()) and BoxInfo.getItem("machinebuild") in ("dm900", "dm920")) or (entry["name"] in HasFBCtuner and entry["frontend_device"] is not None and access("/proc/stb/frontend/%d/fbc_id" % entry["frontend_device"], F_OK))):
				fbc_number += 1
				if fbc_number <= (entry["type"] and "DVB-C" in entry["type"] and 1 or 2):
					entry["fbc"] = [1, fbc_number, fbc_tuner]  # FBC root.
				elif fbc_number <= 8:
					entry["fbc"] = [2, fbc_number, fbc_tuner]  # FBC link.
				if fbc_number == 8:
					fbc_number = 0
					fbc_tuner += 1
			# print(f"[NimManager] DEBUG: Create NIM '{entry}'.")
			self.nim_slots.append(NIM(slot=id, description=entry["name"], nimtype=entry["type"], has_outputs=entry["has_outputs"], internally_connectable=entry["internally_connectable"], multi_type=entry["multi_type"], frontend_id=entry["frontend_device"], i2c=entry["i2c"], is_empty=entry["isempty"], input_name=entry.get("input_name", None), supports_blind_scan=entry["supports_blind_scan"], is_fbc=entry["fbc"], number_of_slots=self.number_of_slots))
		self.configureInputGroups()

	def configureInputGroups(self):
		# Delivery-system capabilities alone do not describe the physical connectors.
		machine = BoxInfo.getItem("machinebuild")
		groups = {}
		for slot in self.nim_slots:
			slot.sharedSatInput = slot.sharedCTInput = -1
			slot.inputGroupSlots = ()
			if slot.frontend_id is None or slot.isFBCTuner() or not all(slot.canBeCompatible(x) for x in ("DVB-S", "DVB-C", "DVB-T")):
				continue
			fixedCombo = BoxInfo.getItem("DreamOneTwo") and slot.description == "Si2169D"
			plugInTriple = machine in ("dm900", "dm920", "dm820", "dm7080") and slot.description == "Si2169C"
			name = slot.input_name or ""
			if not (fixedCombo or plugInTriple) or len(name) != 2 or name[1] not in "12":
				continue
			groups.setdefault((name[0], slot.description, slot.i2c), []).append(slot)
		for slots in groups.values():
			slots.sort(key=lambda x: x.input_name)
			if len(slots) != 2 or slots[0].input_name[1] != "1" or slots[1].input_name[1] != "2" or slots[1].frontend_id != slots[0].frontend_id + 1:
				continue
			sharedSat = slots[0].description == "Si2169D"
			# Use explicit driver input choices when available; older plug-in drivers omit them.
			inputChoices = [fileReadLine(join("/proc/stb/frontend", str(x.frontend_id), "input_choices"), default="", source=MODULE_NAME).split() for x in slots]
			if all(inputChoices):
				sharedSat = inputChoices[0] == inputChoices[1] and len(inputChoices[0]) == 1
			for slot in slots:
				slot.sharedSatInput = slots[0].slot if sharedSat else -1
				slot.sharedCTInput = slots[0].slot
				slot.inputGroupSlots = tuple(x.slot for x in slots)
			print(f"[NimManager] Triple tuner {slots[0].input_name[0]}: slots {slots[0].inputGroupSlots}, {'one shared' if sharedSat else 'two separate'} SAT inputs, one shared C/T input.")

	def hasNimType(self, chktype):
		for slot in self.nim_slots:
			if slot.canBeCompatible(chktype):
				return True
		return False

	def getNimType(self, slotid):
		return self.nim_slots[slotid].type

	def getNimDescription(self, slotid):
		return self.nim_slots[slotid].friendly_full_description

	def getNimName(self, slotid):
		return self.nim_slots[slotid].description

	def getNimSlotInputName(self, slotid):
		return self.nim_slots[slotid].slot_input_name  # Returns just "A", "B", ...

	def getNim(self, slotid):
		return self.nim_slots[slotid]

	def getI2CDevice(self, slotid):
		return self.nim_slots[slotid].getI2C()

	def getNimListOfType(self, type, exception=-1):
		return [x.slot for x in self.nim_slots if x.slot != exception and x.canBeCompatible(type)]  # Returns a list of indexes for NIMs compatible to the given type, except for 'exception'.

	def getEnabledNimListOfType(self, type, exception=-1):
		def enabled(n):
			if n.slot != exception:
				if type.startswith("DVB-S"):
					nim = config.Nims[n.slot].dvbs
				elif type.startswith("DVB-C"):
					nim = config.Nims[n.slot].dvbc
				elif type.startswith("DVB-T"):
					nim = config.Nims[n.slot].dvbt
				elif type.startswith("ATSC"):
					nim = config.Nims[n.slot].atsc
				else:
					return False
				if n.canBeCompatible(type) and nim and hasattr(nim, "configMode") and nim.configMode.value != "nothing":
					if type.startswith("DVB-S") and nim.configMode.value in ("loopthrough", "satposdepends"):
						root_id = nimManager.sec.getRoot(n.slot_id, int(nim.connectedTo.value))
						if n.type == nimManager.nim_slots[root_id].type:  # Check if connected from a DVB-S to DVB-S2 NIM or vice versa.
							return False
					return True
			return False

		return [x.slot for x in self.nim_slots if x.slot != exception and enabled(x)]

	def nimList(self):  # Get a list with the friendly full description.
		return [slot.friendly_full_description for slot in self.nim_slots]

	def nimListCompressed(self):
		return [slot.friendly_full_description_compressed for slot in self.nim_slots if not (slot.isNotFirstFBCTuner() or slot.internally_connectable is not None)]

	def getSlotCount(self):
		return len(self.nim_slots)

	def hasOutputs(self, slotid):
		return self.nim_slots[slotid].hasOutputs()

	def nimInternallyConnectableTo(self, slotid):
		return self.nim_slots[slotid].internallyConnectableTo()

	def nimRemoveInternalLink(self, slotid):
		self.nim_slots[slotid].removeInternalLink()

	def isSameFBCTuner(self, slotid, testslotid):
		nim = self.nim_slots[slotid]
		testnim = self.nim_slots[testslotid]
		if not nim.isFBCTuner() or not testnim.isFBCTuner():
			return True
		return nim.is_fbc[2] == testnim.is_fbc[2]

	def canConnectTo(self, slotid):
		slots = []
		if self.nim_slots[slotid].internallyConnectableTo() is not None:
			slots.append(self.nim_slots[slotid].internallyConnectableTo())
		for tunertype in self.nim_slots[slotid].connectableTo():
			for slot in self.getNimListOfType(tunertype, exception=slotid):
				if self.hasOutputs(slot) and slot not in slots and self.isSameFBCTuner(slotid, slot):
					slots.append(slot)
		# Remove NIMs that have a 'conntectedTo' reference on.
		for testnim in slots[:]:
			if self.nim_slots[testnim].isFBCLink():
				slots.remove(testnim)
				continue
			for nim in self.getNimListOfType("DVB-S", slotid):
				try:
					nimConfig = self.getNimConfig(nim)
					if "configMode" in nimConfig.content.items and nimConfig.configMode.value == "loopthrough" and int(nimConfig.connectedTo.value) == testnim:
						slots.remove(testnim)
						break
				except Exception:
					pass

		slots.sort()
		return slots

	def canEqualTo(self, slotid):
		tunertype = self.getNimType(slotid)
		tunertype = tunertype[:5]  # DVB-S2X --> DVB-S2 --> DVB-S, DVB-T2 --> DVB-T, DVB-C2 --> DVB-C.
		nimList = self.getNimListOfType(tunertype, slotid)
		nimList = [nim for nim in nimList if self.isSameFBCTuner(slotid, nim)]
		for nim in nimList[:]:
			if self.nim_slots[nim].canBeCompatible("DVB-S"):
				mode = self.getNimConfig(nim).dvbs
				if mode.configMode.value == "loopthrough" or mode.configMode.value == "satposdepends":
					nimList.remove(nim)
		return nimList

	def canDependOn(self, slotid, advancedSatposdepends=""):
		tunertype = self.getNimType(slotid)
		tunertype = tunertype[:5]  # DVB-S2X --> DVB-S2 --> DVB-S, DVB-T2 --> DVB-T, DVB-C2 --> DVB-C.
		nimList = self.getNimListOfType(tunertype, slotid)
		positionerList = []
		for nim in nimList[:]:
			if self.nim_slots[nim].canBeCompatible("DVB-S"):
				mode = self.getNimConfig(nim).dvbs
				nimHaveRotor = mode.configMode.value == "simple" and mode.diseqcMode.value in ("positioner", "positioner_select")
				if not nimHaveRotor and mode.configMode.value == "advanced":
					for x in range(3601, 3607):
						lnb = int(mode.advanced.sat[x].lnb.value)
						if lnb != 0:
							nimHaveRotor = True
							break
					if not nimHaveRotor:
						for sat in mode.advanced.sat.values():
							lnb_num = int(sat.lnb.value)
							diseqcmode = lnb_num and mode.advanced.lnb[lnb_num].diseqcMode.value or ""
							if diseqcmode == "1_2":
								nimHaveRotor = True
								break
				if nimHaveRotor:
					if advancedSatposdepends:
						if advancedSatposdepends == "all" or self.nim_slots[nim].isFBCRoot():
							positionerList.append(nim)
					else:
						alreadyConnected = False
						for testnim in nimList:
							testmode = self.getNimConfig(testnim).dvbs
							if testmode.configMode.value == "satposdepends" and int(testmode.connectedTo.value) == int(nim):
								alreadyConnected = True
								break
						if not alreadyConnected:
							positionerList.append(nim)
		return positionerList

	def getNimConfig(self, slotid):
		return config.Nims[slotid]

	def getSatName(self, pos):
		return next((x[1] for x in self.satList if x[0] == pos), _("N/A"))

	def getSatList(self):
		return self.satList

	# Returns True if something is configured to be connected to this NIM.
	# If slotid == -1, returns if something is connected to any NIM.
	#
	def somethingConnected(self, slotid=-1):
		if slotid == -1:
			connected = False
			for id in range(self.getSlotCount()):
				if self.somethingConnected(id):
					connected = True
			return connected
		else:
			res = False
			if self.nim_slots[slotid].canBeCompatible("DVB-S"):
				nim = config.Nims[slotid].dvbs
				configMode = nim.configMode.value
				res = res or (configMode != "nothing")
			if self.nim_slots[slotid].canBeCompatible("DVB-T"):
				nim = config.Nims[slotid].dvbt
				configMode = nim.configMode.value
				res = res or (configMode != "nothing")
			if self.nim_slots[slotid].canBeCompatible("DVB-C"):
				nim = config.Nims[slotid].dvbc
				configMode = nim.configMode.value
				res = res or (configMode != "nothing")
			if self.nim_slots[slotid].canBeCompatible("ATSC"):
				nim = config.Nims[slotid].atsc
				configMode = nim.configMode.value
				res = res or (configMode != "nothing")
			return res

	def getConfiguredLnbForSatellite(self, slotid, nim, orbitalPosition):
		# A reloaded satellite list can contain positions absent from the existing tuner configuration.
		satConfig = nim.advanced.sat.get(orbitalPosition)
		lnbNumber = None
		if satConfig is not None:
			lnbNumber = int(satConfig.lnb.value)
			if lnbNumber == 0:
				return None
			lnb = nim.advanced.lnb.get(lnbNumber)
			if lnb is not None and not isinstance(lnb, ConfigNothing):
				return lnb
		# These queries also run on key presses. Report each incomplete mapping only once.
		warning = (slotid, orbitalPosition, lnbNumber)
		if warning not in self.satelliteConfigWarnings:
			self.satelliteConfigWarnings.add(warning)
			missing = "satellite configuration" if satConfig is None else f"LNB {lnbNumber} configuration"
			print(f"[NimManager] Tuner {slotid}: missing {missing} for position {orbitalPosition}; ignoring this mapping.")
		return None

	def getSatListForNim(self, slotid):
		result = []
		if self.nim_slots[slotid].canBeCompatible("DVB-S"):
			nim = config.Nims[slotid].dvbs
			configMode = nim.configMode.value
			match configMode:
				case "nothing":
					return result
				case "equal":
					slotid = int(nim.connectedTo.value)
					nim = config.Nims[slotid].dvbs
					configMode = nim.configMode.value
				case "loopthrough":
					slotid = self.sec.getRoot(slotid, int(nim.connectedTo.value))
					nim = config.Nims[slotid].dvbs
					configMode = nim.configMode.value
			match configMode:
				case "simple":
					dm = nim.diseqcMode.value
					if dm in ("single", "toneburst_a_b", "diseqc_a_b", "diseqc_a_b_c_d"):
						if nim.diseqcA.orbital_position < 3600:
							result.append(self.satList[nim.diseqcA.index - 2])
					if dm in ("toneburst_a_b", "diseqc_a_b", "diseqc_a_b_c_d"):
						if nim.diseqcB.orbital_position < 3600:
							result.append(self.satList[nim.diseqcB.index - 2])
					if dm == "diseqc_a_b_c_d":
						if nim.diseqcC.orbital_position < 3600:
							result.append(self.satList[nim.diseqcC.index - 2])
						if nim.diseqcD.orbital_position < 3600:
							result.append(self.satList[nim.diseqcD.index - 2])
					if dm == "positioner":
						for x in self.satList:
							result.append(x)
					if dm == "positioner_select":
						for x in self.satList:
							if orbitalPositionInList(x[0], nim.userSatellitesList.value):
								result.append(x)
				case "advanced":
					for x in range(3601, 3605):
						if self.getConfiguredLnbForSatellite(slotid, nim, x) is not None:
							for sat in self.satList:
								result.append(sat)
					if not result:
						for x in self.satList:
							if self.getConfiguredLnbForSatellite(slotid, nim, x[0]) is not None:
								result.append(x)
					for x in range(3605, 3607):
						if self.getConfiguredLnbForSatellite(slotid, nim, x) is not None:
							for user_sat in self.satList:
								if orbitalPositionInList(user_sat[0], nim.advanced.sat[x].userSatellitesList.value) and user_sat not in result:
									result.append(user_sat)
					if self.getConfiguredLnbForSatellite(slotid, nim, 3607) is not None and nim.connectedTo.value.isdigit():
						sourceSlot = int(nim.connectedTo.value)
						if sourceSlot != slotid and 0 <= sourceSlot < len(self.nim_slots):
							for sourceSatellite in self.getRotorSatListForNim(sourceSlot):
								if sourceSatellite not in result:
									result.append(sourceSatellite)
		return result

	def getNimListForSat(self, orb_pos):
		return [nim.slot for nim in self.nim_slots if nim.canBeCompatible("DVB-S") and not nim.isFBCLink() and orb_pos in [sat[0] for sat in self.getSatListForNim(nim.slot)]]

	def getRotorSatListForNim(self, slotid, onlyFirst=False):
		result = []
		if self.nim_slots[slotid].canBeCompatible("DVB-S"):
			nim = config.Nims[slotid].dvbs
			match nim.configMode.value:
				case "simple":
					match nim.diseqcMode.value:
						case "positioner":
							for sat in self.satList:
								if onlyFirst:
									return True
								result.append(sat)
						case "positioner_select":
							for sat in self.satList:
								if orbitalPositionInList(sat[0], nim.userSatellitesList.value):
									if onlyFirst:
										return True
									result.append(sat)
				case "advanced":
					for x in range(3601, 3605):
						if self.getConfiguredLnbForSatellite(slotid, nim, x) is not None:
							for sat in self.satList:
								if onlyFirst:
									return True
								result.append(sat)
					if not result:
						for x in self.satList:
							lnb = self.getConfiguredLnbForSatellite(slotid, nim, x[0])
							if lnb is not None and lnb.diseqcMode.value == "1_2":
								if onlyFirst:
									return True
								result.append(x)
					for x in range(3605, 3607):
						if self.getConfiguredLnbForSatellite(slotid, nim, x) is not None:
							for user_sat in self.satList:
								if orbitalPositionInList(user_sat[0], nim.advanced.sat[x].userSatellitesList.value) and user_sat not in result:
									if onlyFirst:
										return True
									result.append(user_sat)
		return result

	def rotorLastPositionForNim(self, slotid, number=True):
		if not 0 <= slotid < len(self.nim_slots):
			return 9999 if number else _("Not a valid tuner")
		if not self.getRotorSatListForNim(slotid, onlyFirst=True):
			return 9998 if number else _("Rotor is not configured")
		lastRotorPosition = secClass.getInstance().frontendLastRotorOrbitalPosition(slotid)
		if lastRotorPosition == -1:
			return -1 if number else _("Unknown")
		if number:
			return lastRotorPosition
		from Tools.Transponder import orbpos
		return orbpos(lastRotorPosition)


def InitSecParams():
	config.sec = ConfigSubsection()
	x = ConfigInteger(default=25, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_CONT_TONE_DISABLE_BEFORE_DISEQC, configElement.value))
	config.sec.delay_after_continuous_tone_disable_before_diseqc = x
	x = ConfigInteger(default=10, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_FINAL_CONT_TONE_CHANGE, configElement.value))
	config.sec.delay_after_final_continuous_tone_change = x
	x = ConfigInteger(default=10, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_FINAL_VOLTAGE_CHANGE, configElement.value))
	config.sec.delay_after_final_voltage_change = x
	x = ConfigInteger(default=120, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_BETWEEN_DISEQC_REPEATS, configElement.value))
	config.sec.delay_between_diseqc_repeats = x
	x = ConfigInteger(default=100, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_LAST_DISEQC_CMD, configElement.value))
	config.sec.delay_after_last_diseqc_command = x
	x = ConfigInteger(default=50, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_TONEBURST, configElement.value))
	config.sec.delay_after_toneburst = x
	x = ConfigInteger(default=75, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_VOLTAGE_CHANGE_BEFORE_SWITCH_CMDS, configElement.value))
	config.sec.delay_after_change_voltage_before_switch_command = x
	x = ConfigInteger(default=200, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_ENABLE_VOLTAGE_BEFORE_SWITCH_CMDS, configElement.value))
	config.sec.delay_after_enable_voltage_before_switch_command = x
	x = ConfigInteger(default=700, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_BETWEEN_SWITCH_AND_MOTOR_CMD, configElement.value))
	config.sec.delay_between_switch_and_motor_command = x
	x = ConfigInteger(default=500, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_VOLTAGE_CHANGE_BEFORE_MEASURE_IDLE_INPUTPOWER, configElement.value))
	config.sec.delay_after_voltage_change_before_measure_idle_inputpower = x
	x = ConfigInteger(default=900, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_ENABLE_VOLTAGE_BEFORE_MOTOR_CMD, configElement.value))
	config.sec.delay_after_enable_voltage_before_motor_command = x
	x = ConfigInteger(default=500, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_MOTOR_STOP_CMD, configElement.value))
	config.sec.delay_after_motor_stop_command = x
	x = ConfigInteger(default=500, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_VOLTAGE_CHANGE_BEFORE_MOTOR_CMD, configElement.value))
	config.sec.delay_after_voltage_change_before_motor_command = x
	x = ConfigInteger(default=70, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_BEFORE_SEQUENCE_REPEAT, configElement.value))
	config.sec.delay_before_sequence_repeat = x
	x = ConfigInteger(default=360, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.MOTOR_RUNNING_TIMEOUT, configElement.value))
	config.sec.motor_running_timeout = x
	x = ConfigInteger(default=1, limits=(0, 5))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.MOTOR_COMMAND_RETRIES, configElement.value))
	config.sec.motor_command_retries = x
	x = ConfigInteger(default=50, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_DISEQC_RESET_CMD, configElement.value))
	config.sec.delay_after_diseqc_reset_cmd = x
	x = ConfigInteger(default=150, limits=(0, 9999))
	x.addNotifier(lambda configElement: secClass.setParam(secClass.DELAY_AFTER_DISEQC_PERIPHERIAL_POWERON_CMD, configElement.value))
	config.sec.delay_after_diseqc_peripherial_poweron_cmd = x
	config.crash.debugSec.addNotifier(lambda configElement: secClass.setParam(secClass.SEC_DEBUG, int(configElement.value)))

# TODO: Add support for satPos depending NIMs to advanced NIM configuration
# so a second/third/fourth cable from a motorized LNB can used behind a
# DiSEqC 1.0 / DiSEqC 1.1 / Toneburst switch. The C(++) part should/can handle this.
# The configElement should be only visible when DiSEqC 1.2 is disabled.


jess_alias = ("JESS", "UNICABLE2", "SCD2", "EN50607", "EN 50607")
lscr = [f"scr{x}" for x in range(1, 33)]


def LNB_CHOICES():
	return {
		"universal_lnb": _("Universal LNB"),
		"unicable": _("Unicable / JESS"),
		"c_band": _("C-Band"),
		"circular_lnb": _("Circular LNB"),
		"ka_sat": _("KA-SAT"),
		"user_defined": _("User defined")
	}


def UNICABLE_CHOICES():
	return {
		"unicable_lnb": _("Unicable LNB"),
		"unicable_matrix": _("Unicable Matrix"),
		"unicable_user": f"Unicable {_("User defined")}"
	}


# print(f"[NimManager] DEBUG: {LNB_CHOICES()}.")


def InitNimManager(nimmgr, update_slots=None):
	update_slots = [] if update_slots is None else update_slots
	addNimConfig = False
	try:
		config.Nims
	except Exception:
		addNimConfig = True
	if addNimConfig:
		InitSecParams()
		config.Nims = ConfigSubList()
		for x in range(len(nimmgr.nim_slots)):
			tmp = ConfigSubsection()
			tmp.dvbs = ConfigSubsection()
			tmp.dvbc = ConfigSubsection()
			tmp.dvbt = ConfigSubsection()
			tmp.atsc = ConfigSubsection()
			config.Nims.append(tmp)
	lnb_choices_default = "universal_lnb"
	rootDefaults = {}
	unicablelnbproducts = {}
	unicablematrixproducts = {}
	with open(eEnv.resolve("${datadir}/enigma2/unicable.xml")) as fd:
		doc = parse(fd)
	root = doc.getroot()
	entry = root.find("lnb")
	for manufacturer in entry:
		m = {}
		m_update = m.update
		for product in manufacturer:
			p = {}  # New dictionary empty for new product.
			p_update = p.update
			scr = []
			scr_append = scr.append
			scr_pop = scr.pop
			for i in range(len(lscr)):
				scr_append(product.get(lscr[i], "0"))
			for i in range(len(lscr)):
				if scr[len(lscr) - i - 1] == "0":
					scr_pop()
				else:
					break
			p_update({"frequencies": tuple(scr)})  # Add 'scr' frequencies to dictionary product.
			diction = product.get("format", "EN50494").upper()
			diction = "EN50607" if diction in jess_alias else "EN50494"
			p_update({"diction": tuple([diction])})  # Add 'diction' to dictionary product.
			positionsoffset = product.get("positionsoffset", 0)
			p_update({"positionsoffset": tuple([positionsoffset])})  # Add 'positionsoffset' to dictionary product.
			positions = []
			positions_append = positions.append
			positions_append(int(product.get("positions", 1)))
			for cnt in range(positions[0]):
				lof = []
				lof.append(int(product.get("lofl", 9750)))
				lof.append(int(product.get("lofh", 10600)))
				lof.append(int(product.get("threshold", 11700)))
				positions_append(tuple(lof))
			p_update({"positions": tuple(positions)})  # Add 'positons' to dictionary product.
			bootuptime = product.get("bootuptime", 2700)
			p_update({"bootuptime": tuple([bootuptime])})  # Add 'bootuptime' to dictionary product.
			m_update({product.get("name"): p})  # Add dictionary product to dictionary manufacturer.
		unicablelnbproducts.update({manufacturer.get("name"): m})
	entry = root.find("matrix")
	for manufacturer in entry:
		m = {}
		m_update = m.update
		for product in manufacturer:
			p = {}  # New dictionary empty for new product.
			p_update = p.update
			scr = []
			scr_append = scr.append
			scr_pop = scr.pop
			for i in range(len(lscr)):
				scr_append(product.get(lscr[i], "0"))
			for i in range(len(lscr)):
				if scr[len(lscr) - i - 1] == "0":
					scr_pop()
				else:
					break
			p_update({"frequencies": tuple(scr)})  # Add 'scr' frequencies to dictionary product.
			diction = product.get("format", "EN50494").upper()
			diction = "EN50607" if diction in jess_alias else "EN50494"
			p_update({"diction": tuple([diction])})  # Add 'diction' to dictionary product.
			positionsoffset = product.get("positionsoffset", 0)
			p_update({"positionsoffset": tuple([positionsoffset])})  # Add 'positionsoffset' to dictionary product.
			positions = []
			positions_append = positions.append
			positions_append(int(product.get("positions", 1)))
			for cnt in range(positions[0]):
				lof = []
				lof.append(int(product.get("lofl", 9750)))
				lof.append(int(product.get("lofh", 10600)))
				lof.append(int(product.get("threshold", 11700)))
				positions_append(tuple(lof))
			p_update({"positions": tuple(positions)})  # Add 'positons' to dictionary product.
			bootuptime = product.get("bootuptime", 2700)
			p_update({"bootuptime": tuple([bootuptime])})  # Add 'bootuptime' to dictionary product.
			m_update({product.get("name"): p})  # Add dictionary product to dictionary manufacturer.
		unicablematrixproducts.update({manufacturer.get("name"): m})  # Add dictionary manufacturer to dictionary unicablematrixproducts.
	UnicableLnbManufacturers = list(unicablelnbproducts.keys())
	UnicableLnbManufacturers.sort()
	UnicableMatrixManufacturers = list(unicablematrixproducts.keys())
	UnicableMatrixManufacturers.sort()
	unicable_choices_default = "unicable_lnb"
	advanced_lnb_satcr_user_choicesEN50494 = [(f"{i}", f"SatCR {i}") for i in range(1, 9)]
	advanced_lnb_satcr_user_choicesEN50607 = [(f"{i}", f"SatCR {i}") for i in range(1, 33)]
	advanced_lnb_diction_user_choices = [("EN50494", "Unicable(EN50494)"), ("EN50607", "JESS(EN50607)")]
	prio_list = [("-1", _("Auto"))]
	for prio in list(range(65)) + list(range(14000, 14065)) + list(range(19000, 19065)):
		description = ""
		if prio == 0:
			description = _(" (disabled)")
		elif 0 < prio < 65:
			description = _(" (lower than any auto)")
		elif 13999 < prio < 14066:
			description = _(" (higher than rotor any auto)")
		elif 18999 < prio < 19066:
			description = _(" (higher than any auto)")
		prio_list.append((str(prio), str(prio) + description))
	advanced_lnb_csw_choices = [("none", _("None")), ("AA", _("Port A")), ("AB", _("Port B")), ("BA", _("Port C")), ("BB", _("Port D"))]
	advanced_lnb_ucsw_choices = [("0", _("None"))] + [(str(y), _("Input ") + str(y)) for y in range(1, 17)]
	diseqc_mode_choices = [
		("single", _("Single")),
		("toneburst_a_b", _("Tone burst A/B")),
		("diseqc_a_b", "DiSEqC A/B"),
		("diseqc_a_b_c_d", "DiSEqC A/B/C/D"),
		("positioner", _("Positioner")),
		("positioner_select", _("Positioner (selecting satellites)"))
	]
	positioner_mode_choices = [("usals", _("USALS")), ("manual", _("manual"))]
	diseqc_satlist_choices = [(3600, _("automatic"), 1), (3601, _("nothing connected"), 1)] + nimmgr.satList
	longitude_orientation_choices = [("east", _("East")), ("west", _("West"))]
	latitude_orientation_choices = [("north", _("North")), ("south", _("South"))]
	turning_speed_choices = [("fast", _("Fast")), ("slow", _("Slow")), ("fast epoch", _("Fast epoch"))]
	advancedSatGroups = [
		(3601, _("All satellites 1 (USALS)"), 1),
		(3602, _("All satellites 2 (USALS)"), 1),
		(3603, _("All satellites 3 (USALS)"), 1),
		(3604, _("All satellites 4 (USALS)"), 1),
		(3605, _("Selecting satellites 1 (USALS)"), 1),
		(3606, _("Selecting satellites 2 (USALS)"), 1)
	]
	advanced_lnb_choices = [("0", _("Not configured"))] + [(str(y), "LNB " + str(y)) for y in range(1, (maxFixedLnbPositions + 1))]
	advanced_voltage_choices = [("polarization", _("Polarization")), ("13V", "13 V"), ("18V", "18 V")]
	advanced_tonemode_choices = [("band", _("Band")), ("on", _("On")), ("off", _("Off"))]
	advanced_lnb_toneburst_choices = [("none", _("None")), ("A", "A"), ("B", "B")]
	advanced_lnb_allsat_diseqcmode_choices = [("1_2", "1.2")]
	advanced_lnb_satposdepends_diseqcmode_choices = [("none", _("None")), ("1_0", "1.0"), ("1_1", "1.1")]
	advanced_lnb_diseqcmode_choices = [("none", _("None")), ("1_0", "1.0"), ("1_1", "1.1"), ("1_2", "1.2")]
	advanced_lnb_commandOrder1_0_choices = [("ct", "DiSEqC 1.0, toneburst"), ("tc", "toneburst, DiSEqC 1.0")]
	advanced_lnb_commandOrder_choices = [
		("ct", "DiSEqC 1.0, toneburst"),
		("tc", "toneburst, DiSEqC 1.0"),
		("cut", "DiSEqC 1.0, DiSEqC 1.1, toneburst"),
		("tcu", "toneburst, DiSEqC 1.0, DiSEqC 1.1"),
		("uct", "DiSEqC 1.1, DiSEqC 1.0, toneburst"),
		("tuc", "toneburst, DiSEqC 1.1, DiSEqC 1.0")
	]
	advanced_lnb_diseqc_repeat_choices = [
		("none", _("None")),
		("one", "1"),
		("two", "2"),
		("three", "3")
	]
	advanced_lnb_fast_turning_btime = mktime(datetime(1970, 1, 1, 7, 0).timetuple())
	advanced_lnb_fast_turning_etime = mktime(datetime(1970, 1, 1, 19, 0).timetuple())

	def lnbTemplateValue(template, name, default):
		if isinstance(template, ConfigSubsection):
			configElement = template.content.items.get(name)
			if configElement is not None and not isinstance(configElement, ConfigNothing) and hasattr(configElement, "value"):
				return deepcopy(configElement.value)
		return deepcopy(default)

	def lnbTemplateSequenceValue(template, name, default, limits):
		value = lnbTemplateValue(template, name, default)
		if not isinstance(value, (list, tuple)) or len(value) != len(limits):
			return deepcopy(default)
		try:
			return [min(max(int(item), limits[index][0]), limits[index][1]) for index, item in enumerate(value)]
		except (TypeError, ValueError):
			return deepcopy(default)

	def lnbTemplateListValue(template, name, index, default):
		if isinstance(template, ConfigSubsection):
			configList = template.content.items.get(name)
			if isinstance(configList, ConfigSubList) and index < len(configList) and hasattr(configList[index], "value"):
				return deepcopy(configList[index].value)
		return deepcopy(default)

	def lnbTemplateProduct(template, configName, manufacturer):
		if isinstance(template, ConfigSubsection):
			manufacturerDict = template.content.items.get(configName)
			manufacturerConfig = manufacturerDict.get(manufacturer) if isinstance(manufacturerDict, ConfigSubDict) else None
			product = manufacturerConfig.content.items.get("product") if isinstance(manufacturerConfig, ConfigSubsection) else None
			if product is not None and hasattr(product, "value"):
				return product.value
		return None

	def configLOFChanged(configElement):
		if configElement.value == "unicable":
			x = configElement.slot_id
			lnb = configElement.lnb_id
			nim = config.Nims[x].dvbs
			lnbs = nim.advanced.lnb
			section = lnbs[lnb]
			template = getattr(configElement, "lnb_template", None)
			if isinstance(section.unicable, ConfigNothing):
				# Monoblock LNBs also provide profiles for additional satellite positions.
				unicableChoices = UNICABLE_CHOICES()
				# Older settings omit the matrix default for LNBs 2 through 64.
				legacyDefault = "unicable_matrix" if 1 < lnb <= maxFixedLnbPositions else unicable_choices_default
				defaultUnicable = lnbTemplateValue(template, "unicable", legacyDefault)
				if defaultUnicable not in unicableChoices:
					defaultUnicable = legacyDefault
				section.unicable = ConfigSelection(unicableChoices, defaultUnicable)
				# A template is only used for new LNBs, so persist its selected type explicitly.
				section.unicable.save_forced = True

			def fillUnicableConf(unicableproducts, vco_null_check, defaultProduct=None, defaultSlot=0):
				def createManufacturer(manufacturer):
					products = list(unicableproducts[manufacturer].keys())
					products.sort()
					products_valide = []
					products_valide_append = products_valide.append
					tmp = ConfigSubsection()
					tmp.scr = ConfigSubDict()
					tmp.vco = ConfigSubDict()
					tmp.lofl = ConfigSubDict()
					tmp.lofh = ConfigSubDict()
					tmp.loft = ConfigSubDict()
					tmp.bootuptime = ConfigSubDict()
					tmp.positionsoffset = ConfigSubDict()
					tmp.positions = ConfigSubDict()
					tmp.diction = ConfigSubDict()
					for article in products:
						positionsoffsetlist = unicableproducts[manufacturer][article].get("positionsoffset")
						positionsoffset = int(positionsoffsetlist[0])
						positionslist = unicableproducts[manufacturer][article].get("positions")
						positions = int(positionslist[0])
						bootuptimelist = unicableproducts[manufacturer][article].get("bootuptime")
						bootuptime = int(bootuptimelist[0])
						tmp.bootuptime[article] = ConfigSubList()
						tmp.bootuptime[article].append(ConfigInteger(default=bootuptime, limits=(bootuptime, bootuptime)))
						dictionlist = [unicableproducts[manufacturer][article].get("diction")]
						if dictionlist[0][0] != "EN50607" or ((lnb > positionsoffset) and (lnb <= (positions + positionsoffset))):
							tmp.positionsoffset[article] = ConfigSubList()
							tmp.positionsoffset[article].append(ConfigInteger(default=positionsoffset, limits=(positionsoffset, positionsoffset)))
							tmp.positions[article] = ConfigSubList()
							tmp.positions[article].append(ConfigInteger(default=positions, limits=(positions, positions)))
							tmp.diction[article] = ConfigSelection(choices=dictionlist, default=dictionlist[0][0])
							scrlist = []
							scrlist_append = scrlist.append
							vcolist = unicableproducts[manufacturer][article].get("frequencies")
							tmp.vco[article] = ConfigSubList()
							defaultScr = None  # Keep SCR indices for SEC, but default to the first usable user band.
							for cnt in range(1, len(vcolist) + 1):
								vcofreq = int(vcolist[cnt - 1])
								if vcofreq and defaultScr is None:
									defaultScr = f"{cnt}"
								if vcofreq == 0 and vco_null_check:
									scrlist_append((f"{cnt}", f"SCR {cnt} " + _("not used")))
								else:
									scrlist_append((f"{cnt}", f"SCR {cnt}"))
								tmp.vco[article].append(ConfigInteger(default=vcofreq, limits=(vcofreq, vcofreq)))
							tmp.scr[article] = ConfigSelection(choices=scrlist, default=defaultScr or scrlist[0][0])
							tmp.lofl[article] = ConfigSubList()
							tmp.lofh[article] = ConfigSubList()
							tmp.loft[article] = ConfigSubList()
							tmp_lofl_article_append = tmp.lofl[article].append
							tmp_lofh_article_append = tmp.lofh[article].append
							tmp_loft_article_append = tmp.loft[article].append
							for cnt in range(1, positions + 1):
								lofl = int(positionslist[cnt][0])
								lofh = int(positionslist[cnt][1])
								loft = int(positionslist[cnt][2])
								tmp_lofl_article_append(ConfigInteger(default=lofl, limits=(lofl, lofl)))
								tmp_lofh_article_append(ConfigInteger(default=lofh, limits=(lofh, lofh)))
								tmp_loft_article_append(ConfigInteger(default=loft, limits=(loft, loft)))
							products_valide_append(article)
					if len(products_valide) == 0:
						products_valide_append("None")
					productDefault = defaultProduct if defaultProduct in products_valide else products_valide[0]
					tmp.product = ConfigSelection(choices=products_valide, default=productDefault)
					# Default 'scr' needs to be fixed.
					# if defaultSlot and len(tmp.vco[productDefault]) >= int(defaultSlot):
					# 	tmp.scr[productDefault].value = str(defaultSlot)
					return tmp

				return UnicableSubDict(unicableproducts, createManufacturer)

			print("[NimManager] MATRIX.")
			defaultSlot = rootDefaults.get("slotnr", None)
			default = rootDefaults.get("unicable_matrix_manufacturer_default", UnicableMatrixManufacturers[0]) if defaultSlot else lnbTemplateValue(template, "unicableMatrixManufacturer", UnicableMatrixManufacturers[0])
			if default not in UnicableMatrixManufacturers:
				default = UnicableMatrixManufacturers[0]
			defaultProduct = rootDefaults.get("unicable_matrix_product", None) if defaultSlot else lnbTemplateProduct(template, "unicableMatrix", default)
			section.unicableMatrixManufacturer = ConfigSelection(UnicableMatrixManufacturers, default)
			section.unicableMatrix = fillUnicableConf(unicablematrixproducts, True, defaultProduct, defaultSlot)
			print("[NimManager] LNB.")
			defaultSlot = rootDefaults.get("slotnr", None)
			default = rootDefaults.get("unicable_lnb_manufacturer_default", UnicableLnbManufacturers[0]) if defaultSlot else lnbTemplateValue(template, "unicableLnbManufacturer", UnicableLnbManufacturers[0])
			if default not in UnicableLnbManufacturers:
				default = UnicableLnbManufacturers[0]
			defaultProduct = rootDefaults.get("unicable_lnb_product", None) if defaultSlot else lnbTemplateProduct(template, "unicableLnb", default)
			section.unicableLnbManufacturer = ConfigSelection(UnicableLnbManufacturers, default)
			section.unicableLnb = fillUnicableConf(unicablelnbproducts, True, defaultProduct, defaultSlot)
			# TODO satpositions for satcruser.
			section.bootuptimeuser = ConfigInteger(default=lnbTemplateValue(template, "bootuptimeuser", 2700), limits=(0, 15000))
			section.dictionuser = ConfigSelection(advanced_lnb_diction_user_choices, default=lnbTemplateValue(template, "dictionuser", "EN50494"))
			section.satcruserEN50494 = ConfigSelection(advanced_lnb_satcr_user_choicesEN50494, default=lnbTemplateValue(template, "satcruserEN50494", "1"))
			section.satcruserEN50607 = ConfigSelection(advanced_lnb_satcr_user_choicesEN50607, default=lnbTemplateValue(template, "satcruserEN50607", "1"))
			tmpEN50494 = ConfigSubList()
			for index, frequency in enumerate((1284, 1400, 1516, 1632, 1748, 1864, 1980, 2096)):
				tmpEN50494.append(ConfigInteger(default=lnbTemplateListValue(template, "satcrvcouserEN50494", index, frequency), limits=(950, 2150)))
			section.satcrvcouserEN50494 = tmpEN50494
			tmpEN50607 = ConfigSubList()
			for index, frequency in enumerate((1210, 1420, 1680, 2040, 984, 1020, 1056, 1092, 1128, 1164, 1256, 1292, 1328, 1364, 1458, 1494, 1530, 1566, 1602, 1638, 1716, 1752, 1788, 1824, 1860, 1896, 1932, 1968, 2004, 2076, 2112, 2148)):
				tmpEN50607.append(ConfigInteger(default=lnbTemplateListValue(template, "satcrvcouserEN50607", index, frequency), limits=(950, 2150)))
			section.satcrvcouserEN50607 = tmpEN50607
			nim.advanced.unicableconnected = ConfigYesNo(default=False)
			nim.advanced.unicableconnectedTo = ConfigSelection([(str(id), nimmgr.getNimDescription(id)) for id in nimmgr.getNimListOfType("DVB-S") if id != x])
			if nim.advanced.unicableconnected.value is True and nim.advanced.unicableconnectedTo.value != nim.advanced.unicableconnectedTo.saved_value:
				from Tools import Notifications
				from Screens.MessageBox import MessageBox
				nim.advanced.unicableconnected.value = False
				nim.advanced.unicableconnected.save()
				# TODO the following three lines correct the error: "msgid" format string with unnamed arguments cannot be properly localized.
				# tuner1 = chr(int(x) + ord("A"))
				# tuner2 = chr(int(nim.advanced.unicableconnectedTo.saved_value) + ord("A"))
				# txt = _("Misconfigured unicable connection from tuner %(tuner1)s to tuner %(tuner2)s!\nTuner %(tuner1)s option \"connected to\" are disabled now") % locals()
				txt = _("Misconfigured unicable connection from tuner %s to tuner %s!\nTuner %s option \"connected to\" are disabled now") % (chr(int(x) + ord("A")), chr(int(nim.advanced.unicableconnectedTo.saved_value) + ord("A")), chr(int(x) + ord("A")),)
				Notifications.AddPopup(txt, type=MessageBox.TYPE_ERROR, timeout=0, id="UnicableConnectionFailed")
			section.unicableTuningAlgo = ConfigSelection([("reliable", _("reliable")), ("traditional", _("traditional (fast)")), ("reliable_retune", _("reliable, retune")), ("traditional_retune", _("traditional (fast), retune"))], default=lnbTemplateValue(template, "unicableTuningAlgo", "reliable_retune"))
			section.powerInserter = ConfigYesNo(default=lnbTemplateValue(template, "powerInserter", False))
			if rootDefaults.get("slotnr", None):
				section.unicable.value = rootDefaults.get("unicable_choices_default", unicable_choices_default)

	def configDiSEqCModeChanged(configElement):
		section = configElement.section
		template = getattr(configElement, "lnb_template", None)
		if configElement.value == "1_2" and isinstance(section.longitude, ConfigNothing):
			section.longitude = ConfigFloat(default=lnbTemplateSequenceValue(template, "longitude", [5, 100], [(0, 359), (0, 999)]), limits=[(0, 359), (0, 999)])
			section.longitudeOrientation = ConfigSelection(longitude_orientation_choices, lnbTemplateValue(template, "longitudeOrientation", "east"))
			section.latitude = ConfigFloat(default=lnbTemplateSequenceValue(template, "latitude", [50, 767], [(0, 359), (0, 999)]), limits=[(0, 359), (0, 999)])
			section.latitudeOrientation = ConfigSelection(latitude_orientation_choices, lnbTemplateValue(template, "latitudeOrientation", "north"))
			section.tuningstepsize = ConfigFloat(default=lnbTemplateSequenceValue(template, "tuningstepsize", [0, 360], [(0, 9), (0, 999)]), limits=[(0, 9), (0, 999)])
			section.rotorPositions = ConfigInteger(default=lnbTemplateValue(template, "rotorPositions", 99), limits=[1, 999])
			section.turningspeedH = ConfigFloat(default=lnbTemplateSequenceValue(template, "turningspeedH", [2, 3], [(0, 9), (0, 9)]), limits=[(0, 9), (0, 9)])
			section.turningspeedV = ConfigFloat(default=lnbTemplateSequenceValue(template, "turningspeedV", [1, 7], [(0, 9), (0, 9)]), limits=[(0, 9), (0, 9)])
			section.powerMeasurement = ConfigYesNo(default=lnbTemplateValue(template, "powerMeasurement", True))
			section.powerThreshold = ConfigInteger(default=lnbTemplateValue(template, "powerThreshold", 15), limits=(0, 100))
			section.turningSpeed = ConfigSelection(turning_speed_choices, lnbTemplateValue(template, "turningSpeed", "fast"))
			section.fastTurningBegin = ConfigDateTime(default=lnbTemplateValue(template, "fastTurningBegin", advanced_lnb_fast_turning_btime), formatstring=_("%H:%M"), increment=600)
			section.fastTurningEnd = ConfigDateTime(default=lnbTemplateValue(template, "fastTurningEnd", advanced_lnb_fast_turning_etime), formatstring=_("%H:%M"), increment=600)

	def configLNBChanged(configElement):
		x = configElement.slot_id
		nim = config.Nims[x].dvbs
		lnb = int(configElement.value[0] if isinstance(configElement.value, tuple) else configElement.value)
		lnbs = nim.advanced.lnb
		if lnb and lnb not in lnbs:
			# LNB 1 is a better starting point than the generic defaults for another position
			# on the same installation. A saved LNB remains independent and is never migrated.
			useLnb1Template = 1 < lnb <= maxFixedLnbPositions and str(configElement.saved_value) != str(lnb) and str(lnb) not in lnbs.stored_values
			template = lnbs.get(1) if useLnb1Template and isinstance(lnbs.get(1), ConfigSubsection) else None
			if template is not None:
				print(f"[NimManager] Using LNB '1' as initial settings template for LNB '{lnb}'.")
			section = lnbs[lnb] = ConfigSubsection()
			section.lofl = ConfigInteger(default=lnbTemplateValue(template, "lofl", 9750), limits=(0, 99999))
			section.lofh = ConfigInteger(default=lnbTemplateValue(template, "lofh", 10600), limits=(0, 99999))
			section.threshold = ConfigInteger(default=lnbTemplateValue(template, "threshold", 11700), limits=(0, 99999))
			section.increased_voltage = ConfigYesNo(default=lnbTemplateValue(template, "increased_voltage", False))
			section.toneburst = ConfigSelection(advanced_lnb_toneburst_choices, "none")
			section.longitude = ConfigNothing()
			if maxFixedLnbPositions < lnb < maxFixedLnbPositions + MAX_LNB_WILDCARDS:
				tmp = ConfigSelection(advanced_lnb_allsat_diseqcmode_choices, "1_2")
				tmp.section = section
				tmp.lnb_template = template
				configDiSEqCModeChanged(tmp)
			else:
				diseqcChoices = advanced_lnb_satposdepends_diseqcmode_choices if lnb == maxFixedLnbPositions + MAX_LNB_WILDCARDS else advanced_lnb_diseqcmode_choices
				diseqcDefault = lnbTemplateValue(template, "diseqcMode", "none")
				if diseqcDefault not in {choice[0] for choice in diseqcChoices}:
					diseqcDefault = "none"
				tmp = ConfigSelection(diseqcChoices, diseqcDefault)
				tmp.section = section
				tmp.lnb_template = template
				tmp.addNotifier(configDiSEqCModeChanged)
			section.diseqcMode = tmp
			section.commitedDiseqcCommand = ConfigSelection(advanced_lnb_csw_choices)
			section.diseqcPortByPolarization = ConfigYesNo(default=False)
			section.diseqcPortHorizontal = ConfigSelection(["AA", "AB", "BA", "BB"], default="AA")
			section.diseqcPortVertical = ConfigSelection(["AA", "AB", "BA", "BB"], default="AB")
			section.fastDiseqc = ConfigYesNo(default=lnbTemplateValue(template, "fastDiseqc", False))
			section.sequenceRepeat = ConfigYesNo(default=lnbTemplateValue(template, "sequenceRepeat", False))
			section.commandOrder1_0 = ConfigSelection(advanced_lnb_commandOrder1_0_choices, lnbTemplateValue(template, "commandOrder1_0", "ct"))
			section.commandOrder = ConfigSelection(advanced_lnb_commandOrder_choices, lnbTemplateValue(template, "commandOrder", "ct"))
			section.uncommittedDiseqcCommand = ConfigSelection(advanced_lnb_ucsw_choices)
			section.diseqcRepeats = ConfigSelection(advanced_lnb_diseqc_repeat_choices, lnbTemplateValue(template, "diseqcRepeats", "none"))
			section.prio = ConfigSelection(prio_list, lnbTemplateValue(template, "prio", "-1"))
			section.unicable = ConfigNothing()
			section.unicableUseLnb1UserBand = ConfigYesNo(default=False)
			section.unicable_use_pin = ConfigYesNo(default=lnbTemplateValue(template, "unicable_use_pin", False))
			section.unicable_pin = ConfigInteger(default=lnbTemplateValue(template, "unicable_pin", 0), limits=(0, 255))
			section.unicablePosition = ConfigInteger(default=0, limits=(0, 64))
			lofDefault = lnbTemplateValue(template, "lof", lnb_choices_default)
			if lofDefault not in LNB_CHOICES():
				lofDefault = lnb_choices_default
			tmp = ConfigSelection(LNB_CHOICES(), lofDefault)
			tmp.slot_id = x
			tmp.lnb_id = lnb
			tmp.lnb_template = template
			tmp.addNotifier(configLOFChanged, initial_call=False)
			section.lof = tmp
			if tmp.value == "unicable" and isinstance(section.unicable, ConfigNothing):
				configLOFChanged(tmp)
			if rootDefaults.get("slotnr", None):
				section.lof.value = rootDefaults.get("lnb_choices_default", lnb_choices_default)

	def configModeChanged(configMode):
		slot_id = configMode.slot_id
		slot = [slot for slot in nimmgr.nim_slots if slot.slot == slot_id][0]
		nim = config.Nims[slot_id].dvbs
		if configMode.value == "advanced" and (isinstance(nim.advanced, ConfigNothing) or configMode.savedValue == "nothing"):
			# Advanced configuration.
			sat = 192
			oldlnbval = None
			rootDefaults.update({"slotnr": None})
			if not nimmgr.firstRun and slot.isFBCTuner() and not slot.isFBCFirstRoot():
				rootConfigId = slot.getFBCRootId(nimmgr.nim_slots)
				rootConfig = config.Nims[rootConfigId].dvbs
				if rootConfig.configMode.value == "advanced":
					sat = rootConfig.advanced.sats.value
					oldlnb = rootConfig.advanced.sat.get(sat)
					if oldlnb:
						oldlnb = rootConfig.advanced.sat.get(sat).content.items.get("lnb")
						if oldlnb:
							oldlnbval = int(oldlnb.value)
							oldlof = rootConfig.advanced.lnb[oldlnbval].lof.value
							rootDefaults.update({"lnb_choices_default": oldlof})
							if oldlof == "unicable":
								oldlof = rootConfig.advanced.lnb[oldlnbval].unicable.value
								rootDefaults.update({"unicable_choices_default": oldlof})
								if oldlof == "unicable_matrix":
									oldlof = rootConfig.advanced.lnb[oldlnbval].unicableMatrixManufacturer.value
									rootDefaults.update({"unicable_matrix_manufacturer_default": oldlof})
									try:
										product = rootConfig.advanced.lnb[oldlnbval].unicableMatrix[oldlof].product.value
										rootDefaults.update({"unicable_matrix_product": product})
									except Exception as err:
										print(f"[NimManager] configModeChanged: rootDefaults error '{err}'!")
								elif oldlof == "unicable_lnb":
									oldlof = rootConfig.advanced.lnb[oldlnbval].unicableLnbManufacturer.value
									rootDefaults.update({"unicable_lnb_manufacturer_default": oldlof})
									try:
										product = rootConfig.advanced.lnb[oldlnbval].unicableLnb[oldlof].product.value
										rootDefaults.update({"unicable_lnb_product": product})
									except Exception as err:
										print(f"[NimManager] configModeChanged: rootDefaults error '{err}'!")
								rootDefaults.update({"slotnr": slot.getFBCNum()})
							print(f"[NimManager] configModeChanged: slot_id='{slot_id}', rootDefaults='{rootDefaults}'.")
			nim.advanced = ConfigSubsection()
			nim.advanced.sat = ConfigSubDict()
			# The satellite list may have been reloaded since tuner initialization.
			nim.advanced.sats = getConfigSatlist(sat, nimmgr.satList + advancedSatGroups)
			nim.advanced.lnb = ConfigSubDict()
			nim.advanced.lnb[0] = ConfigNothing()
			for x in nimmgr.satList:
				tmp = ConfigSubsection()
				tmp.voltage = ConfigSelection(advanced_voltage_choices, "polarization")
				tmp.tonemode = ConfigSelection(advanced_tonemode_choices, "band")
				tmp.usals = ConfigYesNo(True)
				tmp.rotorposition = ConfigInteger(default=1, limits=(1, 255))
				lnb = ConfigSelection(advanced_lnb_choices, "0")
				lnb.slot_id = slot_id
				lnb.addNotifier(configLNBChanged, initial_call=False)
				tmp.lnb = lnb
				nim.advanced.sat[x[0]] = tmp
				if oldlnbval is not None and sat == x[0]:
					nim.advanced.sat[x[0]].lnb.value = oldlnbval
			for x in range(3601, 3608):
				tmp = ConfigSubsection()
				tmp.voltage = ConfigSelection(advanced_voltage_choices, "polarization")
				tmp.tonemode = ConfigSelection(advanced_tonemode_choices, "band")
				tmp.usals = ConfigYesNo(default=True)
				tmp.userSatellitesList = ConfigText("[]")
				tmp.rotorposition = ConfigInteger(default=1, limits=(1, 255))
				lnbnum = maxFixedLnbPositions + x - 3600
				lnb = ConfigSelection([("0", _("Not configured")), (str(lnbnum), f"LNB {lnbnum}")], "0")
				lnb.slot_id = slot_id
				lnb.addNotifier(configLNBChanged, initial_call=False)
				tmp.lnb = lnb
				nim.advanced.sat[x] = tmp

	def scpcSearchRangeChanged(configElement):
		fe_id = configElement.fe_id
		# slot_id = configElement.slot_id
		# name = nimmgr.nim_slots[slot_id].description
		fileName = f"/proc/stb/frontend/{fe_id}/use_scpc_optimized_search_range"
		if exists(fileName):
			fileWriteLine(fileName, "1" if configElement.value else "0", source=MODULE_NAME)

	def toneAmplitudeChanged(configElement):
		fe_id = configElement.fe_id
		# slot_id = configElement.slot_id
		fileName = f"/proc/stb/frontend/{fe_id}/tone_amplitude"
		if exists(fileName):
			fileWriteLine(fileName, configElement.value, source=MODULE_NAME)

	def t2miRawModeChanged(configElement):
		fe_id = configElement.fe_id
		# slot_id = configElement.slot_id
		fileName = f"/proc/stb/frontend/{fe_id}/t2mirawmode"
		if exists(fileName):
			fileWriteLine(fileName, configElement.value, source=MODULE_NAME)

	def connectedToChanged(slot_id, nimmgr, configElement):
		configMode = nimmgr.getNimConfig(slot_id).dvbs.configMode
		if configMode.value == "loopthrough":
			internally_connectable = nimmgr.nimInternallyConnectableTo(slot_id)
			dest_slot = configElement.value
			desc = _("internally loopthrough to") if internally_connectable is not None and int(internally_connectable) == int(dest_slot) else _("externally loopthrough to")
			configMode.choices.updateItemDescription(configMode.index, desc)

	def createSatConfig(nim, x, empty_slots):
		try:
			nim.toneAmplitude
		except Exception:
			nim.toneAmplitude = ConfigSelection([("11", "340mV"), ("10", "360mV"), ("9", "600mV"), ("8", "700mV"), ("7", "800mV"), ("6", "900mV"), ("5", "1100mV")], "7")
			nim.toneAmplitude.fe_id = x - empty_slots
			nim.toneAmplitude.slot_id = x
			nim.toneAmplitude.addNotifier(toneAmplitudeChanged)
			nim.scpcSearchRange = ConfigYesNo(False)
			nim.scpcSearchRange.fe_id = x - empty_slots
			nim.scpcSearchRange.slot_id = x
			nim.scpcSearchRange.addNotifier(scpcSearchRangeChanged)
			nim.t2miRawMode = ConfigSelection([("disable", _("disabled")), ("enable", _("enabled"))], "disable")
			nim.t2miRawMode.fe_id = x - empty_slots
			nim.t2miRawMode.slot_id = x
			nim.t2miRawMode.addNotifier(t2miRawModeChanged)
			nim.diseqc13V = ConfigYesNo(False)
			nim.diseqcMode = ConfigSelection(diseqc_mode_choices, "single")
			nim.connectedTo = ConfigSelection([(str(id), nimmgr.getNimDescription(id)) for id in nimmgr.getNimListOfType("DVB-S") if id != x])
			nim.simpleSingleSendDiSEqC = ConfigYesNo(False)
			nim.simpleDiSEqCSetVoltageTone = ConfigYesNo(True)
			nim.simpleDiSEqCOnlyOnSatChange = ConfigYesNo(False)
			nim.simpleDiSEqCSetCircularLNB = ConfigYesNo(True)
			nim.autoDiSEqCOrderSingle = ConfigSelection([("all", _("All")), ("astra", _("Central Europe")), ("east", _("Eastern satellites")), ("west", _("Western satellites")), ("circular", _("Circular LNB"))], "all")
			nim.autoDiSEqCOrder = ConfigSelection([("all", _("All")), ("astra", _("Central Europe")), ("east", _("Eastern satellites")), ("west", _("Western satellites"))], "all")
			nim.diseqcA = ConfigSatlist(list=diseqc_satlist_choices)
			nim.diseqcB = ConfigSatlist(list=diseqc_satlist_choices)
			nim.diseqcC = ConfigSatlist(list=diseqc_satlist_choices)
			nim.diseqcD = ConfigSatlist(list=diseqc_satlist_choices)
			nim.positionerMode = ConfigSelection(positioner_mode_choices, "usals")
			nim.userSatellitesList = ConfigText("[]")
			nim.pressOKtoList = ConfigNothing()
			nim.longitude = ConfigFloat(default=[5, 100], limits=[(0, 359), (0, 999)])
			nim.longitudeOrientation = ConfigSelection(longitude_orientation_choices, "east")
			nim.latitude = ConfigFloat(default=[50, 767], limits=[(0, 359), (0, 999)])
			nim.latitudeOrientation = ConfigSelection(latitude_orientation_choices, "north")
			nim.tuningstepsize = ConfigFloat(default=[0, 360], limits=[(0, 9), (0, 999)])
			nim.rotorPositions = ConfigInteger(default=99, limits=[1, 999])
			nim.lastsatrotorposition = ConfigText()
			nim.turningspeedH = ConfigFloat(default=[2, 3], limits=[(0, 9), (0, 9)])
			nim.turningspeedV = ConfigFloat(default=[1, 7], limits=[(0, 9), (0, 9)])
			nim.powerMeasurement = ConfigYesNo(True)
			nim.powerThreshold = ConfigInteger(default=BoxInfo.getItem("machinebuild") == "dm8000" and 15 or 50, limits=(0, 100))
			nim.turningSpeed = ConfigSelection(turning_speed_choices, "fast")
			btime = datetime(1970, 1, 1, 7, 0)
			nim.fastTurningBegin = ConfigDateTime(default=mktime(btime.timetuple()), formatstring=_("%H:%M"), increment=900)
			etime = datetime(1970, 1, 1, 19, 0)
			nim.fastTurningEnd = ConfigDateTime(default=mktime(etime.timetuple()), formatstring=_("%H:%M"), increment=900)
			if exists(f"/proc/stb/frontend/{x}/input"):
				nim.input = ConfigSelection([("A", _("Input 1")), ("B", _("Input 2"))], "A")
			else:
				nim.input = ConfigSelection([("A", _("Input 1"))], "A")

	def createCableConfig(nim, x):
		try:
			nim.scan_networkid
		except Exception:
			choices = [(x[0], x[0]) for x in nimmgr.cablesList]
			nim.scan_networkid = ConfigInteger(default=0, limits=(0, 99999))
			possible_scan_types = [("bands", _("Frequency bands")), ("steps", _("Frequency steps")), ("provider", _("Provider"))]
			nim.scan_provider = ConfigSelection(choices=choices)
			nim.scan_type = ConfigSelection(default="provider", choices=possible_scan_types)
			nim.scan_band_EU_VHF_I = ConfigYesNo(default=True)
			nim.scan_band_EU_MID = ConfigYesNo(default=True)
			nim.scan_band_EU_VHF_III = ConfigYesNo(default=True)
			nim.scan_band_EU_UHF_IV = ConfigYesNo(default=True)
			nim.scan_band_EU_UHF_V = ConfigYesNo(default=True)
			nim.scan_band_EU_SUPER = ConfigYesNo(default=True)
			nim.scan_band_EU_HYPER = ConfigYesNo(default=True)
			nim.scan_band_US_LOW = ConfigYesNo(default=False)
			nim.scan_band_US_MID = ConfigYesNo(default=False)
			nim.scan_band_US_HIGH = ConfigYesNo(default=False)
			nim.scan_band_US_SUPER = ConfigYesNo(default=False)
			nim.scan_band_US_HYPER = ConfigYesNo(default=False)
			nim.scan_frequency_steps = ConfigInteger(default=1000, limits=(1000, 10000))
			nim.scan_mod_qam16 = ConfigYesNo(default=False)
			nim.scan_mod_qam32 = ConfigYesNo(default=False)
			nim.scan_mod_qam64 = ConfigYesNo(default=True)
			nim.scan_mod_qam128 = ConfigYesNo(default=False)
			nim.scan_mod_qam256 = ConfigYesNo(default=True)
			nim.scan_sr_6900 = ConfigYesNo(default=True)
			nim.scan_sr_6875 = ConfigYesNo(default=True)
			nim.scan_sr_ext1 = ConfigInteger(default=0, limits=(0, 7230))
			nim.scan_sr_ext2 = ConfigInteger(default=0, limits=(0, 7230))
		if not hasattr(nim, "settingsConfigured"):
			nim.settingsConfigured = ConfigYesNo(default=False)

	def createTerrestrialConfig(nim, x):
		try:
			nim.terrestrial
		except Exception:
			items = [(x[0], x[0]) for x in nimmgr.terrestrialsList]
			nim.terrestrial = ConfigSelection(choices=items)
			nim.terrestrial_5V = ConfigOnOff()
		if not hasattr(nim, "settingsConfigured"):
			nim.settingsConfigured = ConfigYesNo(default=False)

	def createATSCConfig(nim, x):
		try:
			nim.atsc
		except Exception:
			items = [(x[0], x[0]) for x in nimmgr.atscList]
			nim.atsc = ConfigSelection(choices=items)

	try:
		for slot in nimmgr.nim_slots:
			if slot.frontend_id is not None:
				frontendIndex = slot.frontend_id if nimmgr.firstRun else slot.slot
				types = [x for x in ("DVB-C", "DVB-T", "DVB-T2", "DVB-S", "DVB-S2", "DVB-S2X", "ATSC") if eDVBResourceManager.getInstance().frontendIsCompatible(frontendIndex, x)]
				if "DVB-T2" in types:  # DVB-T2 implies DVB-T support.
					types.remove("DVB-T")
				if "DVB-S2" in types:  # DVB-S2 implies DVB-S support.
					types.remove("DVB-S")
				if "DVB-S2X" in types:  # DVB-S2X implies DVB-S2 support.
					types.remove("DVB-S2")
				if len(types) > 1:
					slot.multi_type = {}
					for tunertype in types:
						slot.multi_type[str(types.index(tunertype))] = tunertype
	except Exception:
		pass
	empty_slots = 0
	for slot in nimmgr.nim_slots:
		slot_id = slot.slot
		nim = config.Nims[slot_id]
		nim.force_legacy_signal_stats = ConfigYesNo(default=False)
		if slot.canBeCompatible("DVB-S"):
			nim = config.Nims[slot_id].dvbs
			createSatConfig(nim, slot_id, empty_slots)
			config_mode_choices = [("nothing", _("nothing connected")),
				("simple", _("simple")), ("advanced", _("advanced"))]
			if len(nimmgr.getNimListOfType(slot.type, exception=slot_id)) > 0:
				config_mode_choices.append(("equal", _("equal to")))
				config_mode_choices.append(("satposdepends", _("Second cable of motorized LNB")))
			if len(nimmgr.canConnectTo(slot_id)) > 0:
				config_mode_choices.append(("loopthrough", _("loopthrough to")))
			default = "nothing" if slot.isMultiType() else "simple"
			if slot.isFBCLink():
				config_mode_choices = {"nothing": _("FBC automatic"), "advanced": _("FBC SCR (Unicable/JESS)")}
				rootconfig = slot.getFBCRootConfig(nimmgr.nim_slots)
				default = "advanced" if rootconfig and rootconfig.configMode.value == "advanced" else "nothing"
				default = "nothing"
			nim.advanced = ConfigNothing()
			tmp = ConfigSelection(choices=config_mode_choices, default=default)
			# Persist every MultiType mode explicitly across driver reinitialization.
			tmp.save_forced = slot.isMultiType()
			tmp.slot_id = slot_id
			tmp.addNotifier(configModeChanged, initial_call=False)
			nim.configMode = tmp
			nim.configMode.connectedToChanged = boundFunction(connectedToChanged, slot_id, nimmgr)
			nim.connectedTo.addNotifier(boundFunction(connectedToChanged, slot_id, nimmgr), initial_call=False)
		configChoices = [
			("enabled", _("enabled")),
			("nothing", _("nothing connected"))
		]
		if slot.canBeCompatible("DVB-C"):
			nim = config.Nims[slot_id].dvbc
			default = "nothing" if slot.isMultiType() or BoxInfo.getItem("displaybrand") == "Beyonwiz" else "enabled"
			nim.configMode = ConfigSelection(default=default, choices=configChoices)
			nim.configMode.save_forced = slot.isMultiType()
			createCableConfig(nim, slot_id)
		if slot.canBeCompatible("DVB-T"):
			nim = config.Nims[slot_id].dvbt
			default = "nothing" if slot.isMultiType() else "enabled"
			nim.configMode = ConfigSelection(default=default, choices=configChoices)
			nim.configMode.save_forced = slot.isMultiType()
			createTerrestrialConfig(nim, slot_id)
		if slot.canBeCompatible("ATSC"):
			nim = config.Nims[slot_id].atsc
			nim.configMode = ConfigSelection(default="nothing" if slot.isMultiType() else "enabled", choices=configChoices)
			nim.configMode.save_forced = slot.isMultiType()
			createATSCConfig(nim, slot_id)
		if not (slot.canBeCompatible("DVB-S") or slot.canBeCompatible("DVB-T") or slot.canBeCompatible("DVB-C") or slot.canBeCompatible("ATSC")):
			empty_slots += 1
			nim.configMode = ConfigSelection(choices={"nothing": _("disabled")}, default="nothing")
			if slot.type is not None:
				print(f"[NimManager] Error: Please add support for this frontend type '{slot.type}'!")
	nimmgr.sec = SecConfigure(nimmgr)

	def tunerTypeChanged(nimmgr, configElement):
		if int(iDVBFrontend.dvb_api_version) < 5 or BoxInfo.getItem("brand") in ("vuplus",):
			print(f"[NimManager] The 'dvb_api_version' is '{iDVBFrontend.dvb_api_version}' (api <5 or old style tuner driver).")
			fe_id = configElement.fe_id
			slot = nimmgr.nim_slots[fe_id]
			raw_channel = eDVBResourceManager.getInstance().allocateRawChannel(fe_id)
			if raw_channel is None:
				print("[NimManager] Error: No raw channel, type change failed!")
				return False
			frontend = raw_channel.getFrontend()
			if frontend is None:
				print("[NimManager] Error: No frontend, type change failed.")
				return False
			if slot.isMultiType():
				eDVBResourceManager.getInstance().setFrontendType(slot.frontend_id, "dummy", False)  # To force a clear of 'm_delsys_whitelist'.
				types = slot.getMultiTypeList()
				for FeType in list(types.values()):
					if FeType in ("DVB-S", "DVB-S2", "DVB-S2X") and config.Nims[slot.slot].dvbs.configMode.value == "nothing":
						continue
					elif FeType in ("DVB-T", "DVB-T2") and config.Nims[slot.slot].dvbt.configMode.value == "nothing":
						continue
					elif FeType in ("DVB-C", "DVB-C2") and config.Nims[slot.slot].dvbc.configMode.value == "nothing":
						continue
					elif FeType in ("ATSC") and config.Nims[slot.slot].atsc.configMode.value == "nothing":
						continue
					eDVBResourceManager.getInstance().setFrontendType(slot.frontend_id, FeType, True)
			else:
				eDVBResourceManager.getInstance().setFrontendType(slot.frontend_id, slot.getType())
			system = configElement.getText()
			if exists(f"/proc/stb/frontend/{fe_id}/mode"):
				cur_type = int(open(f"/proc/stb/frontend/{fe_id}/mode").read())
				if cur_type != int(configElement.value):
					print(f"[NimManager] tunerTypeChanged: Feid '{fe_id}' from '{cur_type}' to mode '{int(configElement.value)}'.")
					try:
						oldvalue = open("/sys/module/dvb_core/parameters/dvb_shutdown_timeout").readline()
						with open("/sys/module/dvb_core/parameters/dvb_shutdown_timeout", "w") as fd:
							fd.write("0")
					except OSError:
						print("[NimManager] No '/sys/module/dvb_core/parameters/dvb_shutdown_timeout available'.")
					for fe_item in iDVBFrontendDict.items():
						if fe_item[1] == system:
							frontend.overrideType(fe_item[0])
							break
					frontend.closeFrontend()
					with open(f"/proc/stb/frontend/{fe_id}/mode", "w") as fd:
						fd.write(configElement.value)
					frontend.reopenFrontend()
					try:
						with open("/sys/module/dvb_core/parameters/dvb_shutdown_timeout", "w") as fd:
							fd.write(oldvalue)
					except OSError:
						print("[NimManager] No '/sys/module/dvb_core/parameters/dvb_shutdown_timeout available'.")
					nimmgr.enumerateNIMs()
				else:
					print(f"[NimManager] Tuner type is already '{cur_type}'.")
			else:
				print(f"[NimManager] Error: Path '/proc/stb/frontend/{fe_id}/mode' not found!")
	empty_slots = 0
	for slot in nimmgr.nim_slots:
		slot_id = slot.slot
		nim = config.Nims[slot_id]
		addMultiType = False
		try:
			nim.multiType
		except Exception:
			if slot.description.find("Sundtek SkyTV Ultimate III") > -1:
				print("[NimManager] Sundtek SkyTV Ultimate III detected, multiType = 'False'.")
				addMultiType = False
			else:
				addMultiType = True
		if slot.isMultiType() and addMultiType:
			typeList = []
			default = "0"
			for _id in list(slot.getMultiTypeList().keys()):
				_type = slot.getMultiTypeList()[_id]
				typeList.append((_id, _type))
				if BoxInfo.getItem("displaybrand") == "Beyonwiz" and _type.startswith("DVB-T"):
					default = _id
			nim.multiType = ConfigSelection(typeList, default)
			nim.multiType.fe_id = slot_id - empty_slots
			nim.multiType.addNotifier(boundFunction(tunerTypeChanged, nimmgr))

		print(f"[NimManager] Slot name is '{slot.input_name}', description is '{slot.description}', multitype is {slot.isMultiType()}, NIM type is {slot.getType()}.")
	empty_slots = 0
	for slot in nimmgr.nim_slots:
		slot_id = slot.slot
		empty = True
		if update_slots and (slot_id not in update_slots):
			continue
		if slot.canBeCompatible("DVB-S"):
			createSatConfig(config.Nims[slot_id].dvbs, slot_id, empty_slots)
			empty = False
		if slot.canBeCompatible("DVB-C"):
			createCableConfig(config.Nims[slot_id].dvbc, slot_id)
			empty = False
		if slot.canBeCompatible("DVB-T"):
			createTerrestrialConfig(config.Nims[slot_id].dvbt, slot_id)
			empty = False
		if slot.canBeCompatible("ATSC"):
			createATSCConfig(config.Nims[slot_id].atsc, slot_id)
			empty = False
		if empty:
			empty_slots += 1


nimManager = NimManager()
nimmanager = nimManager
