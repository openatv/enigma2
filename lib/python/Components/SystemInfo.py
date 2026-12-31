from ast import literal_eval
from binascii import hexlify
from glob import glob
from hashlib import md5
from locale import format_string
from os import listdir, readlink, stat, uname
from os.path import basename, exists, isfile, islink, join
from platform import libc_ver
from re import fullmatch, search
from sys import version as pyversion
from time import localtime, strftime

from enigma import Misc_Options, eDBoxLCD, eDVBCIInterfaces, eDVBResourceManager, eGetEnigmaDebugLvl, getE2Rev, getGraphicsInfo, getOARev

from Tools.Directories import SCOPE_LIBDIR, SCOPE_SKINS, fileCheck, fileExists, fileHas, fileReadLine, fileReadLines, isPluginInstalled, pathExists, resolveFilename
from Tools.MultiBoot import MultiBoot

MODULE_NAME = __name__.split(".")[-1]
SOFTCAM = "/etc/init.d/softcam"
NOEMU = "/etc/enigma2/noemu"
DEGREE = "\u00B0"


class BoxInformation:  # To maintain data integrity class variables should not be accessed from outside of this class!
	def __init__(self):
		self.immutableList = []
		self.boxInfo = {}
		self.enigmaInfoList = []
		self.enigmaConfList = []
		lines = fileReadLines(join(resolveFilename(SCOPE_LIBDIR), "enigma.info"), source=MODULE_NAME)
		if lines:
			modified = self.checkChecksum(lines)
			if modified:
				print("[SystemInfo] WARNING: Enigma information file checksum is incorrect!  File appears to have been modified.")
				self.boxInfo["checksumerror"] = True
			else:
				print("[SystemInfo] Enigma information file checksum is correct.")
				self.boxInfo["checksumerror"] = False
			for line in lines:
				if line.startswith("#") or line.strip() == "":
					continue
				if "=" in line:
					item, value = (x.strip() for x in line.split("=", 1))
					if item:
						self.immutableList.append(item)
						self.enigmaInfoList.append(item)
						try:
							self.boxInfo[item] = literal_eval(value)
						except Exception:  # Remove this code when the build system is updated.
							self.boxInfo[item] = value
						# except Exception as err:  # Activate this replacement code when the build system is updated.
						# 	print(f"[SystemInfo] Error: Information variable '{item}' with a value of '{value}' can not be loaded into BoxInfo!  ({err})")
			self.enigmaInfoList = sorted(self.enigmaInfoList)
			print("[SystemInfo] Enigma information file data loaded into BoxInfo.")
		else:
			print("[SystemInfo] ERROR: Enigma information file is not available!  The system is unlikely to boot or operate correctly.")
		lines = fileReadLines(join(resolveFilename(SCOPE_LIBDIR), "enigma.conf"), source=MODULE_NAME)
		if lines:
			print("[SystemInfo] Enigma config override file available and data loaded into BoxInfo.")
			self.boxInfo["overrideactive"] = True
			for line in lines:
				if line.startswith("#") or line.strip() == "":
					continue
				if "=" in line:
					item, value = (x.strip() for x in line.split("=", 1))
					if item:
						self.enigmaConfList.append(item)
						if item in self.boxInfo:
							print(f"[SystemInfo] Note: Enigma information value '{item}' with value '{self.boxInfo[item]}' being overridden to '{value}'.")
						try:
							self.boxInfo[item] = literal_eval(value)
						except Exception:  # Remove this code when the build system is updated.
							self.boxInfo[item] = value
						# except Exception as err:  # Activate this replacement code when the build system is updated.
						# 	print(f"[SystemInfo] Error: Information override variable '{item}' with a value of '{value}' can not be loaded into BoxInfo!  ({err})")
			self.enigmaConfList = sorted(self.enigmaConfList)
		else:
			self.boxInfo["overrideactive"] = False

	def checkChecksum(self, lines):
		value = "Undefined!"
		data = []
		for line in lines:
			if line.startswith("checksum"):
				item, value = (x.strip() for x in line.split("=", 1))
			else:
				data.append(line)
		data.append("")
		result = md5(bytearray("\n".join(data), "UTF-8", errors="ignore")).hexdigest()  # NOSONAR
		return value != result

	def getEnigmaInfoList(self):
		return self.enigmaInfoList

	def getEnigmaConfList(self):
		return self.enigmaConfList

	def getItemsList(self):
		return sorted(list(self.boxInfo.keys()))

	def getItem(self, item, default=None):
		return self.boxInfo.get(item, default)

	def setItem(self, item, value, immutable=False):
		if item in self.immutableList:
			print(f"[BoxInfo] Error: Item '{item}' is immutable and can not be {'changed' if item in self.boxInfo else 'added'}!")
			return False
		if immutable:
			self.immutableList.append(item)
		self.boxInfo[item] = value
		return True

	def setMutableItem(self, item, value):
		self.boxInfo[item] = value

	def deleteItem(self, item):
		if item in self.immutableList:
			print(f"[BoxInfo] Error: Item '{item}' is immutable and can not be deleted!")
		elif item in self.boxInfo:
			del self.boxInfo[item]
			return True
		return False

# Hardware related functions

	def getCPUSerial(self):
		result = _("Undefined")
		for line in fileReadLines("/proc/cpuinfo", default=[], source=MODULE_NAME):
			if line[0:6] == "Serial":
				result = line[10:26]
				break
		return result

	def getCPUSpeedMhz(self):
		result = 0
		model = self.getItem("model")
		if model in ("hzero", "h8", "sfx6008", "sfx6018"):
			result = 1200
		elif model in ("dms922x", "dreamseven"):
			result = 1800
		elif model == "vu7376duo":
			result = 2100
		return result

	def getCPUInfoString(self):
		cpuCount = 0
		cpuSpeedStr = "-"
		cpuSpeedMhz = self.getCPUSpeedMhz()
		clusterSpeeds = []
		processor = ""
		for line in fileReadLines("/proc/cpuinfo", default=[], source=MODULE_NAME):
			line = [x.strip() for x in line.strip().split(":", 1)]
			if not processor and line[0] in ("system type", "model name", "Processor"):
				processor = line[1].split()[0]
			elif not cpuSpeedMhz and line[0] == "cpu MHz":
				cpuSpeedMhz = float(line[1])
			elif line[0] == "processor":
				cpuCount += 1
		if not cpuCount:
			cpuCount = len(glob("/sys/devices/system/cpu/cpu[0-9]*"))
		if not cpuCount:
			cpuCount = 1
		if processor.startswith("ARM") and isfile("/proc/stb/info/chipset"):
			processor = f"{fileReadLine("/proc/stb/info/chipset", default="", source=MODULE_NAME).upper()} ({processor})"
		if not cpuSpeedMhz:
			for policy in sorted(glob("/sys/devices/system/cpu/cpufreq/policy*")):  # One policy per cluster, in the order of getCPUCurrentSpeed().
				khz = fileReadLine(f"{policy}/cpuinfo_max_freq", default="", source=MODULE_NAME)
				if khz.isdigit():
					clusterSpeeds.append(format_string("%.1f", int(khz) / 1000000))
			cpuSpeed = fileReadLine("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", default="", source=MODULE_NAME)
			if cpuSpeed:
				cpuSpeedMhz = int(cpuSpeed) / 1000
			else:
				try:
					cpuSpeedMhz = int(int(hexlify(open("/sys/firmware/devicetree/base/cpus/cpu@0/clock-frequency", "rb").read()), 16) / 100000000) * 100
				except Exception:
					cpuSpeedMhz = 1500
		temperature = None
		if isfile("/proc/stb/fp/temp_sensor_avs"):
			temperature = fileReadLine("/proc/stb/fp/temp_sensor_avs", default=None, source=MODULE_NAME)
		elif isfile("/proc/stb/power/avs"):
			temperature = fileReadLine("/proc/stb/power/avs", default=None, source=MODULE_NAME)
		elif isfile("/sys/devices/virtual/thermal/thermal_zone0/temp"):
			temperature = fileReadLine("/sys/devices/virtual/thermal/thermal_zone0/temp", default=None, source=MODULE_NAME)
			if temperature:
				temperature = int(temperature) / 1000
		elif isfile("/sys/class/thermal/thermal_zone0/temp"):
			temperature = fileReadLine("/sys/class/thermal/thermal_zone0/temp", default=None, source=MODULE_NAME)
			if temperature:
				temperature = int(temperature) / 1000
		elif isfile("/proc/hisi/msp/pm_cpu"):
			for line in fileReadLines("/proc/hisi/msp/pm_cpu", default=[], source=MODULE_NAME):
				if "temperature = " in line:
					temperature = int(line.split("temperature = ")[1].split()[0])
					# break  # Without this break the code returns the last line containing the string!
		cpuSpeedStr = _("%s GHz") % format_string("%.1f", cpuSpeedMhz / 1000) if cpuSpeedMhz and cpuSpeedMhz >= 1000 else _("%d MHz") % int(cpuSpeedMhz)
		if len(set(clusterSpeeds)) > 1:  # Clusters of different speed, like 4 x 1.0 GHz and 4 x 1.8 GHz.
			cpuSpeedStr = _("%s GHz") % " / ".join(clusterSpeeds)
		if temperature:
			temperature = f"{format_string("%.1f", temperature) if isinstance(temperature, float) else temperature}{DEGREE}C"
		return (processor, cpuSpeedStr, ngettext("%d core", "%d cores", cpuCount) % cpuCount, temperature or "")

	def getSystemTemperature(self):
		if isfile("/proc/stb/sensors/temp0/value"):
			temperature = fileReadLine("/proc/stb/sensors/temp0/value", default=None, source=MODULE_NAME)
		elif isfile("/proc/stb/sensors/temp/value"):
			temperature = fileReadLine("/proc/stb/sensors/temp/value", default=None, source=MODULE_NAME)
		elif isfile("/proc/stb/fp/temp_sensor"):
			temperature = fileReadLine("/proc/stb/fp/temp_sensor", default=None, source=MODULE_NAME)
		else:
			temperature = None
		return f"{temperature}{DEGREE}C" if temperature else ""

	def getRAMTemperature(self):
		result = ""
		for zone in glob("/sys/class/thermal/thermal_zone*"):
			if fileReadLine(f"{zone}/type", default="", source=MODULE_NAME) in ("ddr_thermal", "ddr-thermal"):
				temperature = fileReadLine(f"{zone}/temp", default="", source=MODULE_NAME)
				if temperature.lstrip("-").isdigit():
					result = f"{format_string("%.1f", int(temperature) / 1000)}{DEGREE}C"
					break
		return result

	def getCPUCurrentSpeed(self):
		speeds = []
		for policy in sorted(glob("/sys/devices/system/cpu/cpufreq/policy*")):
			khz = fileReadLine(f"{policy}/scaling_cur_freq", default="", source=MODULE_NAME)
			if khz.isdigit():
				speeds.append(int(khz) / 1000)  # MHz, one entry per cluster
		result = ""
		if speeds:
			if max(speeds) >= 1000:
				result = _("%s GHz") % " / ".join(format_string("%.1f", x / 1000) for x in speeds)
			else:
				result = _("%s MHz") % " / ".join(str(int(x)) for x in speeds)
			for device in glob("/sys/class/thermal/cooling_device*"):
				if fileReadLine(f"{device}/type", default="", source=MODULE_NAME).startswith(("thermal-cpufreq", "cpufreq-")):
					state = fileReadLine(f"{device}/cur_state", default="0", source=MODULE_NAME)
					if state.isdigit() and int(state) > 0:
						result = f"{result} ({_("throttled")})"
						break
		return result

	def getCPUBrand(self):
		socFamily = self.getItem("socfamily")
		if self.getItem("AmlogicFamily") or socFamily in ("gxbb", "gxl", "m6"):  # Amlogic without the vendor's user space of AmlogicFamily:
			result = "Amlogic"
		elif self.getItem("HiSilicon"):
			result = "HiSilicon"
		elif socFamily.startswith("smp"):
			result = "Sigma Designs"
		elif socFamily.startswith("sun"):
			result = "Allwinner"
		elif socFamily.startswith("bcm") or self.getItem("brand") == "rpi":
			result = "Broadcom"
		else:
			print("[BoxInfo] Error: No CPU brand!")
			result = _("Undefined")
		return result

	def getCPUArch(self):
		if self.getItem("ArchIsARM64"):
			result = _("ARM64")
		elif self.getItem("ArchIsARM"):
			result = _("ARM")
		else:
			result = _("Mipsel")
		return result

	def getFlashType(self):
		if self.getItem("SmallFlash"):
			result = _("Small - Tiny image")
		elif self.getItem("MiddleFlash"):
			result = _("Middle - Lite image")
		else:
			result = _("Normal - Standard image")
		return result

	def getDriverInstalledDate(self):
		result = None
		for template in ("/var/lib/opkg/info/*dvb-modules*.control", "/var/lib/opkg/info/*dvb-proxy*.control", "/var/lib/opkg/info/*platform-util*.control"):
			fileNames = glob(template)
			if fileNames:
				for line in fileReadLines(fileNames[0], default=[], source=MODULE_NAME):
					if line[0:8] == "Version:":
						value = line[8:].strip()
						match = search(r"\d{8}", value)
						result = match[0] if match else value
						break
			if result:
				break
		return result if result else _("Unknown")

	def getBoxUptime(self):
		upTime = fileReadLine("/proc/uptime", default=None, source=MODULE_NAME)
		if upTime:
			seconds = int(upTime.split(".")[0])
			times = []
			if seconds > 86400:
				days = seconds // 86400
				seconds = seconds % 86400
				times.append(ngettext("%d Day", "%d Days", days) % days)
			hours = seconds // 3600
			minutes = (seconds % 3600) // 60
			times.append(ngettext("%d Hour", "%d Hours", hours) % hours)
			times.append(ngettext("%d Minute", "%d Minutes", minutes) % minutes)
			result = " ".join(times)
		else:
			result = "-"
		return result

	def getKernelVersionString(self):
		version = fileReadLine("/proc/version", default="", source=MODULE_NAME)
		return version.split(" ", 4)[2].split("-", 2)[0] if version else _("Unknown")

	def getFlashDateString(self):
		try:
			localTime = localtime(stat("/home").st_ctime)
			# TRANSLATORS: This is a strftime date format, translate it to the local date order.
			result = strftime(_("%Y-%m-%d"), localTime) if localTime.tm_year >= 2011 else _("Unknown")
		except Exception:
			result = _("Unknown")
		return result

	def getGlibcVersion(self):
		try:
			result = libc_ver()[1]
		except Exception:
			print("[BoxInfo] Error: Get glibc version failed!")
			result = _("Unknown")
		return result

	def getGccVersion(self):
		try:
			result = pyversion.split("[GCC ")[1].replace("]", "")
		except Exception:
			print("[BoxInfo] Error: Get gcc version failed!")
			result = _("Unknown")
		return result

	def getPythonVersionString(self):
		try:
			result = pyversion.split(" ")[0]
		except Exception:
			result = _("Unknown")
		return result

	def getImageVersionString(self):
		return str(self.getItem("imageversion"))

	def getBuildDateString(self):
		version = fileReadLine("/etc/version", default="", source=MODULE_NAME)
		return f"{version[:4]}-{version[4:6]}-{version[6:8]}" if version else _("Unknown")

	def getUpdateDateString(self):
		build = self.getItem("compiledate")
		return f"{build[:4]}-{build[4:6]}-{build[6:]}" if build and build.isdigit() else _("Unknown")

	def getVersionFromOpkg(self, fileName):
		return next((line[9:].split("+")[0] for line in fileReadLines(f"/var/lib/opkg/info/{fileName}.control", default=[], source=MODULE_NAME) if line.startswith("Version:")), _("Not Installed"))


BoxInfo = BoxInformation()


class SystemInformation(dict):
	def __getitem__(self, item):
		return BoxInfo.boxInfo[item]

	def __setitem__(self, item, value):
		if item in BoxInfo.immutableList:
			print(f"[SystemInfo] Error: Item '{item}' is immutable and can not be {'changed' if item in BoxInfo.boxInfo else 'added'}!")
		else:
			BoxInfo.boxInfo[item] = value

	def __delitem__(self, item):
		if item in BoxInfo.immutableList:
			print(f"[SystemInfo] Error: Item '{item}' is immutable and can not be deleted!")
		else:
			del BoxInfo.boxInfo[item]

	def get(self, item, default=None):
		return BoxInfo.boxInfo[item] if item in BoxInfo.boxInfo else default


SystemInfo = SystemInformation()

ARCHITECTURE = BoxInfo.getItem("architecture")
BRAND = BoxInfo.getItem("brand")
MODEL = BoxInfo.getItem("model")
SOC_FAMILY = BoxInfo.getItem("socfamily")
DISPLAYTYPE = BoxInfo.getItem("displaytype")
MTDROOTFS = BoxInfo.getItem("mtdrootfs")
DISPLAYMODEL = BoxInfo.getItem("displaymodel")
DISPLAYBRAND = BoxInfo.getItem("displaybrand")
MACHINEBUILD = BoxInfo.getItem("machinebuild")

BoxInfo.setItem("DreamOneTwo", MODEL == "dms922x")
BoxInfo.setItem("GTMediaCombo", MACHINEBUILD in {"gtcombo", "gtxcombo"})
# Boxes that open the BoxPortal instead of the movie list.
BoxInfo.setItem("BoxPortal", DISPLAYBRAND == "GI" or MACHINEBUILD.startswith(("ini", "venton")))
# Boxes that use the extended remote control type list in RemoteControlType setup.
BoxInfo.setItem("RCTypeExtended", BRAND in ("broadmedia", "octagon", "odin", "protek", "ultramini") or MACHINEBUILD in ("et7000", "et7100", "et7200", "et7500", "et7x00", "et8500") or MODEL in ("et1x000", "et13000"))
# Amlogic linux-gtx driver stack: SM1 (S905X3) and SC2 (S905X4) share kernel, decoder and demux drivers.
BoxInfo.setItem("AmlogicSM1", SOC_FAMILY in ("amlogic-sm1", "amlogic-sc2"))


def getBoxDisplayName():  # This function returns a tuple like ("BRANDNAME", "BOXNAME")
	return (DISPLAYBRAND, DISPLAYMODEL)


# Parse the boot commandline.
# cmdline = fileReadLine("/proc/cmdline", source=MODULE_NAME)
# cmdline = {k: v.strip('"') for k, v in findall(r'(\S+)=(".*?"|\S+)', cmdline)}

def getDemodVersion():
	version = None
	if exists("/proc/stb/info/nim_firmware_version"):
		version = fileReadLine("/proc/stb/info/nim_firmware_version")
	return version and version.strip()


def getNumVideoDecoders():
	if BoxInfo.getItem("AmlogicSM1") and exists("/dev/amstream_vframe"):
		return 2 if exists("/sys/class/video/axis_pip") else 1
	numVideoDecoders = 0
	while fileExists(f"/dev/dvb/adapter0/video{numVideoDecoders}", "f"):
		numVideoDecoders += 1
	return numVideoDecoders


def countFrontpanelLEDs():
	numLeds = fileExists("/proc/stb/fp/led_set_pattern") and 1 or 0
	while fileExists(f"/proc/stb/fp/led{numLeds}_pattern"):
		numLeds += 1
	return numLeds


def getRCFile(ext):
	filename = resolveFilename(SCOPE_SKINS, join("hardware", f"{BoxInfo.getItem('rcname')}.{ext}"))
	if not isfile(filename):
		filename = resolveFilename(SCOPE_SKINS, join("hardware", f"dmm1.{ext}"))
	return filename


def getKernelVersion():  # Version of the package of the running kernel, with its git revision when it is built from git.
	result = BoxInfo.getItem("kernel")
	version = next((line[9:].strip() for line in fileReadLines(f"/var/lib/opkg/info/kernel-image-{uname().release}.control", default=[], source=MODULE_NAME) if line.startswith("Version:")), "")
	if version:
		parts = version.split(":", 1)[-1].rsplit("-", 1)[0].split("+")
		result = f"{parts[0]} ({parts[-1][:10]})" if len(parts) > 1 and fullmatch(r"[0-9a-f]{7,40}", parts[-1]) else parts[0]
	return result


def getChipsetString():
	if MODEL == "dm7435":
		chipset = "7435"
	elif MODEL in ("dm520", "dm525"):
		chipset = "73625"
	elif MODEL in ("dm7252s", "et13000"):
		chipset = "7252S"
	elif MODEL in ("hd51", "vs1500", "h7", "h17"):
		chipset = "7251S"
	elif BoxInfo.getItem("DreamOneTwo"):
		chipset = "S922X"
	else:
		chipset = fileReadLine("/proc/stb/info/chipset", default=_("Undefined"), source=MODULE_NAME)
		chipset = chipset.lower().replace("\n", "").replace("bcm", "").replace("brcm", "").replace("sti", "")
	return chipset


def hasInitCam():
	result = False
	for cam in listdir("/etc/init.d"):
		if cam.startswith("softcam.") and not cam.endswith("None"):
			result = True
			break
	return result


def hasInitCardServer():
	for cam in listdir("/etc/init.d"):
		if cam.startswith("cardserver.") and not cam.endswith("None"):
			return True
	return False


def hasSoftcamEmu():
	return False if isfile(NOEMU) else len(glob("/etc/*.emu")) > 0


def hasSoftcam():
	if not isfile(NOEMU):
		for cam in listdir("/etc/init.d"):
			if cam.startswith(("softcam.", "cardserver.")) and not cam.endswith("None"):
				return True
	return False


def getSysSoftcam():
	currentSysCam = ""
	if isfile(SOFTCAM) and islink(SOFTCAM) and not readlink(SOFTCAM).lower().endswith("none"):
		try:
			sysCam = readlink(SOFTCAM).replace("softcam.", "")
			for cam in ("oscam", "ncam", "cccam"):
				if basename(sysCam).lower().startswith(cam):
					currentSysCam = cam
					break
		except OSError:
			pass
	return currentSysCam


def getCurrentSoftcam():
	cam = "None"
	if islink(SOFTCAM):
		try:
			cam = readlink(SOFTCAM).replace("softcam.", "")
		except OSError:
			pass
	return cam


def getSoftcams():
	cams = sorted([cam.replace("softcam.", "") for cam in listdir("/etc/init.d") if cam.startswith("softcam.")])
	if "None" in cams:
		cams.remove("None")
		cams.insert(0, "None")
	return cams


def updateSysSoftCam():
	BoxInfo.setMutableItem("ShowOscamInfo", getSysSoftcam() in ("oscam", "ncam"))
	BoxInfo.setMutableItem("ShowCCCamInfo", getSysSoftcam() in ("cccam",))
	BoxInfo.setMutableItem("HasSoftcamEmu", hasSoftcamEmu())
	BoxInfo.setMutableItem("Softcams", getSoftcams())
	BoxInfo.setMutableItem("CurrentSoftcam", getCurrentSoftcam())


def getBoxName():
	box = MACHINEBUILD
	machinename = DISPLAYMODEL.lower()
	if box in ("uniboxhd1", "uniboxhd2", "uniboxhd3"):
		box = "ventonhdx"
	elif box == "odinm6":
		box = machinename
	elif box == "inihde" and machinename == "hd-1000":
		box = "sezam-1000hd"
	elif box == "ventonhdx" and machinename == "hd-5000":
		box = "sezam-5000hd"
	elif box == "ventonhdx" and machinename == "premium twin":
		box = "miraclebox-twin"
	elif box == "xp1000" and machinename == "sf8 hd":
		box = "sf8"
	elif box.startswith("et") and box not in ("et8000", "et8500", "et8500s", "et10000"):
		box = f"{box[0:3]}x00"
	elif box == "odinm9":
		box = "maram9"
	elif box.startswith("sf8008m"):
		box = "sf8008m"
	elif box.startswith("sf8008"):
		box = "sf8008"
	elif box.startswith("ustym4kpro"):
		box = "ustym4kpro"
	elif box.startswith("twinboxlcdci"):
		box = "twinboxlcd"
	elif box == "sfx6018":
		box = "sfx6008"
	elif box == "sx888":
		box = "sx88v2"
	return box


def getWakeOnLANType(fileName):
	value = ""
	if fileName:
		value = fileReadLine(fileName)
	choices = ("disable", "enable")
	for values in (("off", "on"), ("0", "1")):
		if value in values:
			choices = values
	return choices


class VideoCodec:  # Stream type to codec name mapping.
	NAMES = (
		"MPEG2", "AVC", "H263", "VC1", "MPEG4-VC", "VC1-SM", "MPEG1", "HEVC", "VP8", "VP9", "XVID",
		"N/A 11", "N/A 12", "DIVX 3.11", "DIVX 4", "DIVX 5", "AVS", "N/A 17", "VP6", "N/A 19", "N/A 20", "SPARK"
	)
	EXTRA_NAMES = {40: "AVS2"}

	@staticmethod
	def getName(videoType, default="N/A"):
		return VideoCodec.NAMES[videoType] if 0 <= videoType < len(VideoCodec.NAMES) else VideoCodec.EXTRA_NAMES.get(videoType, default)


def getTVButtonMode():  # TV/RADIO button bitmask: 1 = TV toggles TV/Radio, 2 = TV opens movie list, 4 = RADIO toggles TV/Radio.
	if MACHINEBUILD.startswith("gb") or MACHINEBUILD in ("classm", "genius", "evo", "galaxym6"):
		mode = 5
	elif MACHINEBUILD in ("gtcombo", "gtxcombo", "amlx3sd", "amlx4sd", "amlgxlsd", "sf8008", "sf8008m", "sx988", "ip8", "og2ott4k", "og2s4k", "sfx6008"):
		mode = 1
	elif MACHINEBUILD in ("uniboxhd1", "uniboxhd2", "uniboxhd3", "sezam5000hd", "mbtwin"):
		mode = 6
	elif MACHINEBUILD == "beyonwizt3":
		mode = 4
	else:
		mode = 0
	return mode


BoxInfo.setItem("DebugLevel", eGetEnigmaDebugLvl())
BoxInfo.setItem("TVButtonMode", getTVButtonMode())
BoxInfo.setItem("InDebugMode", eGetEnigmaDebugLvl() >= 4)
BoxInfo.setItem("KernelVersion", getKernelVersion())
BoxInfo.setItem("HasEGLRenderer", BoxInfo.getItem("e2egl", False))  # Image capability, also visible when the framebuffer is active.
BoxInfo.setMutableItem("e2egl", getGraphicsInfo().get("backend", "") == "e2egl")

BoxInfo.setItem("RCImage", getRCFile("png"))
BoxInfo.setItem("RCMapping", getRCFile("xml"))
BoxInfo.setItem("RemoteEnable", MACHINEBUILD in ("dm800",))
repeat = 400 if MACHINEBUILD in ("maram9", "classm", "axodin", "axodinc", "starsatlx", "genius", "evo", "galaxym6") else 100
BoxInfo.setItem("RemoteRepeat", repeat)
BoxInfo.setItem("RemoteDelay", 200 if repeat == 400 else 700)

BoxInfo.setItem("HDMI-PreEmphasis", fileExists("/proc/stb/hdmi/preemphasis"))

try:
	branch = getE2Rev()
	if "+" in branch:
		branch = branch.split("+")[1]
	branch = f"?sha={branch}"
except IndexError:
	branch = ""
try:
	oaBranch = getOARev()
	oaBranch = f"?sha={oaBranch}" if oaBranch else ""
except Exception:
	oaBranch = ""
commitLogs = [
	("OpenATV Enigma2", f"https://api.github.com/repos/openatv/enigma2/commits{branch}"),
	("OE-Alliance Core", f"https://api.github.com/repos/oe-alliance/oe-alliance-core/commits{oaBranch}"),
	("OE-Alliance Plugins", "https://api.github.com/search/commits?q=org:oe-alliance-plugins+is:public&sort=committer-date&order=desc&per_page=30"),
	("OE-Mirrors", "https://api.github.com/search/commits?q=org:oe-mirrors+is:public&sort=committer-date&order=desc&per_page=30"),
	("OpenWebif", "https://api.github.com/repos/oe-alliance/OpenWebif/commits"),
	("MetrixHD Skin", "https://api.github.com/repos/openatv/MetrixHD/commits")
]
BoxInfo.setItem("InformationCommitLogs", commitLogs)
# NOTE: Return the welcome text back to Information.py until SystemInfo can process translation requests.
#
# welcome = [
# 	_("Welcome to %s") % BoxInfo.getItem("displaydistro", "Enigma2")
# ]
# BoxInfo.setItem("InformationDistributionWelcome", welcome)

BoxInfo.setItem("12V_Output", Misc_Options.getInstance().detected_12V_output())  # FIXME : Do we need this?
BoxInfo.setItem("3DMode", fileCheck("/proc/stb/fb/3dmode") or fileCheck("/proc/stb/fb/primary/3d"))
BoxInfo.setItem("3DZNorm", fileCheck("/proc/stb/fb/znorm") or fileCheck("/proc/stb/fb/primary/zoffset"))
BoxInfo.setItem("7segment", DISPLAYTYPE in ("7segment",))
BoxInfo.setItem("AmlogicFamily", SOC_FAMILY.startswith(("aml", "meson")) or exists("/proc/device-tree/amlogic-dt-id") or exists("/usr/bin/amlhalt") or exists("/sys/module/amports"))
BoxInfo.setItem("ArchIsARM64", ARCHITECTURE == "aarch64" or "64" in ARCHITECTURE)
BoxInfo.setItem("ArchIsARM", ARCHITECTURE.startswith(("arm", "cortex")))
BoxInfo.setItem("Blindscan", isPluginInstalled("Blindscan"))
BoxInfo.setItem("BoxName", getBoxName())
BoxInfo.setItem("CanMeasureFrontendInputPower", eDVBResourceManager.getInstance().canMeasureFrontendInputPower())
BoxInfo.setItem("canMultiBoot", MultiBoot.canMultiBoot())
BoxInfo.setItem("DisplayDigitsOnly", MODEL in ("h7", "h17") and exists("/proc/stb/power/vfd"))  # These displays can't show letters.
BoxInfo.setItem("HasNewNativeMultiboot", exists("/.newMB"))
BoxInfo.setItem("HasKexecMultiboot", fileHas("/proc/cmdline", "kexec=1"))
BoxInfo.setItem("HasSoftCSA", exists("/sys/module/dmxcsa"))
BoxInfo.setItem("cankexec", BoxInfo.getItem("kexecmb") and fileExists("/usr/bin/kernel_auto.bin") and fileExists("/usr/bin/STARTUP.cpio.gz") and not BoxInfo.getItem("HasKexecMultiboot"))
BoxInfo.setItem("HasChkrootMultiboot", (MultiBoot.isFat32("/dev/block/by-name/others") or fileExists("/dev/block/by-name/startup")) and not BoxInfo.getItem("DreamOneTwo"))
BoxInfo.setItem("canchkroot", (BoxInfo.getItem("hasUBIMB") or fileExists("/dev/block/by-name/others")) and not BoxInfo.getItem("HasChkrootMultiboot") and not fileExists("/etc/.disableChkroot"))
BoxInfo.setItem("CanNotDoSimultaneousTranscodeAndPIP", MACHINEBUILD in ("vusolo4k", "gbquad4k", "gbquad4kpro", "gbue4k", "vuduo4klite"))
BoxInfo.setItem("canRecovery", MODEL in ("hd51", "vs1500", "h7", "8100s") and ("disk.img", "mmcblk0p1") or MODEL in ("xc7439", "ed72604") and ("emmc.img", "mmcblk1p1") or MODEL in ("gbmv200", "ocmv200", "sx988", "ip8", "ustym4kpro", "ustym4kottpremium", "ustym4ks2ottx", "beyonwizv2", "viper4k", "og2ott4k", "og2s4k", "sx88v2", "sx888") and ("usb_update.bin", "none"))
BoxInfo.setItem("CanUse3DModeChoices", fileExists("/proc/stb/fb/3dmode_choices") and True or False)
BoxInfo.setItem("ChipsetString", getChipsetString(), immutable=True)
BoxInfo.setItem("CIPlusHelper", exists("/usr/bin/ciplushelper"))
BoxInfo.setItem("DeepstandbySupport", MODEL != "dm800")
BoxInfo.setItem("DNSCrypt", fileExists("/usr/bin/dnscrypt-proxy"))
BoxInfo.setItem("FBLCDDisplay", fileCheck("/proc/stb/fb/sd_detach"))
BoxInfo.setItem("Fan", fileCheck("/proc/stb/fp/fan"))
BoxInfo.setItem("FanPWM", BoxInfo.getItem("Fan") and fileCheck("/proc/stb/fp/fan_pwm"))
BoxInfo.setItem("ForceLNBPowerChanged", fileCheck("/proc/stb/frontend/fbc/force_lnbon"))
BoxInfo.setItem("ForceToneBurstChanged", fileCheck("/proc/stb/frontend/fbc/force_toneburst"))
BoxInfo.setItem("FrontpanelDisplay", fileExists("/dev/dbox/oled0") or fileExists("/dev/dbox/lcd0"))
BoxInfo.setItem("GBWOL", fileExists("/usr/bin/gigablue_wol"))
BoxInfo.setItem("grautec", fileExists("/tmp/usbtft"))
try:
	# The driver reports hexadecimal bpp. Legacy colorlcd128 branding also
	# includes monochrome OLEDs, so the build flag alone is not sufficient.
	colorFrontpanel = int(fileReadLine("/proc/stb/lcd/bpp", default="0"), 16) > 8
except ValueError:
	colorFrontpanel = False
BoxInfo.setItem("ColorFrontpanelDisplay", bool(BoxInfo.getItem("FrontpanelDisplay") and DISPLAYTYPE not in ("7segment", "textlcd") and (colorFrontpanel or BoxInfo.getItem("grautec") or DISPLAYTYPE in ("colorlcd160", "colorlcd220", "colorlcd240", "colorlcd390", "colorlcd400", "colorlcd480", "colorlcd720", "colorlcd800"))))
BoxInfo.setItem("GraphicLCD", MACHINEBUILD in ("vuultimo", "xpeedlx3", "et10000", "mutant2400", "quadbox2400", "sezammarvel", "atemionemesis", "mbultra", "beyonwizt4", "osmio4kplus"))
BoxInfo.setItem("HasExternalPIP", MODEL != "xt7413" and fileCheck("/proc/stb/vmpeg/1/external"))
BoxInfo.setItem("HasFullHDSkinSupport", MODEL not in ("et4000", "et5000", "sh1", "hd500c", "hd1100", "xp1000", "lc"))
BoxInfo.setItem("HasHiSi", pathExists("/proc/hisi"))
BoxInfo.setItem("hasPIPVisibleProc", fileCheck("/proc/stb/vmpeg/1/visible"))
BoxInfo.setItem("HasGPT", BoxInfo.getItem("DreamOneTwo") and pathExists("/dev/mmcblk0p7"))
BoxInfo.setItem("HasMMC", fileHas("/proc/cmdline", "root=/dev/mmcblk") or MultiBoot.canMultiBoot() and fileHas("/proc/cmdline", "root=/dev/sda"))
BoxInfo.setItem("HasSDmmc", MultiBoot.canMultiBoot() and "sd" in MultiBoot.getBootSlots().get("2", "") and "mmcblk" in MTDROOTFS)
BoxInfo.setItem("HasSDswap", MODEL in ("h9", "i55plus") and pathExists("/dev/mmcblk0p1"))
BoxInfo.setItem("HaveCISSL", fileCheck("/etc/ssl/certs/customer.pem") and fileCheck("/etc/ssl/certs/device.pem"))
BoxInfo.setItem("HaveID", fileCheck("/etc/.id"))
BoxInfo.setItem("HAVEINITCAM", hasInitCam())
BoxInfo.setItem("HAVEINITCARDSERVER", hasInitCardServer())
BoxInfo.setItem("HaveTouchSensor", MACHINEBUILD in ("dm520", "dm525", "dm900", "dm920"))
BoxInfo.setItem("HDMICEC", fileExists("/dev/hdmi_cec") or fileExists("/dev/cec0") or fileExists("/dev/cec") or fileExists("/dev/misc/hdmi_cec0"))
BoxInfo.setItem("HDMIin", BoxInfo.getItem("hdmifhdin") or BoxInfo.getItem("hdmihdin"))
BoxInfo.setItem("HDMIinPiP", BoxInfo.getItem("HDMIin") and BRAND != "dreambox")
BoxInfo.setItem("HiSilicon", SOC_FAMILY.startswith("hisi") or exists("/proc/hisi") or exists("/usr/bin/hihalt") or exists("/usr/lib/hisilicon"))
BoxInfo.setItem("LcdDisplay", fileExists("/dev/dbox/lcd0"))
BoxInfo.setItem("LcdLiveTV", fileCheck("/proc/stb/fb/sd_detach") or fileCheck("/proc/stb/lcd/live_enable"))
BoxInfo.setItem("LcdLiveTVPiP", fileCheck("/proc/stb/lcd/live_decoder"))
BoxInfo.setItem("LCDMiniTV", fileExists("/proc/stb/lcd/mode"))
BoxInfo.setItem("LCDMiniTVPiP", BoxInfo.getItem("LCDMiniTV") and MACHINEBUILD not in ("gb800ueplus", "gbquad4k", "gbquad4kpro", "gbue4k", "vuduo4klite"))
BoxInfo.setItem("LCDSKIN", fileExists("/usr/share/enigma2/display"))
BoxInfo.setItem("LCDSKINSetup", fileExists("/usr/share/enigma2/display") and DISPLAYTYPE not in ("7segment",))
BoxInfo.setItem("LEDButtons", MACHINEBUILD == "vuultimo")
BoxInfo.setItem("LEDColorControl", fileExists("/proc/stb/fp/led_color"))
BoxInfo.setItem("LEDPowerColor", fileExists("/proc/stb/fp/ledpowercolor"))
BoxInfo.setItem("LEDStandbyColor", fileExists("/proc/stb/fp/ledstandbycolor"))
BoxInfo.setItem("LEDSuspendColor", fileExists("/proc/stb/fp/ledsuspendledcolor"))
BoxInfo.setItem("MiddleFlash", BoxInfo.getItem("middleflash") and not BoxInfo.getItem("smallflash"))
BoxInfo.setItem("MiniTV", fileCheck("/proc/stb/fb/sd_detach") or fileCheck("/proc/stb/lcd/live_enable"))
BoxInfo.setItem("NumFrontpanelLEDs", countFrontpanelLEDs())
BoxInfo.setItem("NumVideoDecoders", getNumVideoDecoders())
BoxInfo.setItem("OledDisplay", fileExists("/dev/dbox/oled0") or MACHINEBUILD in ("osminiplus",))
BoxInfo.setItem("PIPAvailable", BoxInfo.getItem("NumVideoDecoders", 1) > 1)
BoxInfo.setItem("Power4x7On", fileExists("/proc/stb/fp/power4x7on"))
BoxInfo.setItem("Power4x7Standby", fileExists("/proc/stb/fp/power4x7standby"))
BoxInfo.setItem("Power4x7Suspend", fileExists("/proc/stb/fp/power4x7suspend"))
BoxInfo.setItem("PowerLed", fileExists("/proc/stb/power/powerled"))
BoxInfo.setItem("PowerLed2", fileExists("/proc/stb/power/powerled2"))
BoxInfo.setItem("PowerLedRecordingBlink", fileExists("/sys/module/ledtrig_stbfp/parameters/blink"))
BoxInfo.setItem("RecoveryMode", fileCheck("/proc/stb/fp/boot_mode") or BoxInfo.getItem("DreamOneTwo"))
BoxInfo.setItem("Satfinder", isPluginInstalled("Satfinder"))
BoxInfo.setItem("SmallFlash", BoxInfo.getItem("smallflash"))
BoxInfo.setItem("SmallBoxWizard", fileExists("/etc/smallbox-wizard.done"))
BoxInfo.setItem("SoftCam", hasSoftcam())
BoxInfo.setItem("StandbyPowerLed", fileExists("/proc/stb/power/standbyled"))
BoxInfo.setItem("STi", SOC_FAMILY.startswith("sti"))
BoxInfo.setItem("SuspendPowerLed", fileExists("/proc/stb/power/suspendled"))
BoxInfo.setItem("USETunersetup", BoxInfo.getItem("ForceLNBPowerChanged") or BoxInfo.getItem("ForceToneBurstChanged"))
BoxInfo.setItem("VFD_scroll_repeats", eDBoxLCD.getInstance().get_VFD_scroll_repeats())
BoxInfo.setItem("VFD_scroll_delay", eDBoxLCD.getInstance().get_VFD_scroll_delay())
BoxInfo.setItem("VFD_initial_scroll_delay", eDBoxLCD.getInstance().get_VFD_initial_scroll_delay())
BoxInfo.setItem("VFD_final_scroll_delay", eDBoxLCD.getInstance().get_VFD_final_scroll_delay())
BoxInfo.setItem("VideoDestinationConfigurable", fileExists("/proc/stb/vmpeg/0/dst_left") or fileExists("/sys/class/video/axis"))
BoxInfo.setItem("WakeOnLAN", fileCheck("/proc/stb/power/wol") or fileCheck("/proc/stb/fp/wol") or fileCheck("/proc/stb/fp/phy_powered"))
BoxInfo.setItem("WakeOnLANType", getWakeOnLANType(BoxInfo.getItem("WakeOnLAN")))
BoxInfo.setItem("XcoreVFD", MODEL in ("xc7346", "xc7439"))
BoxInfo.setItem("ZapMode", fileCheck("/proc/stb/video/zapmode") or fileCheck("/proc/stb/video/zapping_mode"))
BoxInfo.setItem("DisplaySetup", MACHINEBUILD != "dreamone")
BoxInfo.setItem("DM9X0", MODEL == "dm7252s")


# Dont't sort.
BoxInfo.setItem("ConfigDisplay", BoxInfo.getItem("FrontpanelDisplay") and DISPLAYTYPE not in ("7segment",))
BoxInfo.setItem("dFlash", exists("/usr/lib/enigma2/python/Plugins/Extensions/dFlash"))
BoxInfo.setItem("dBackup", not BoxInfo.getItem("dFlash") and exists("/usr/lib/enigma2/python/Plugins/Extensions/dBackup"))
BoxInfo.setItem("ImageBackup", not BoxInfo.getItem("dFlash") and not BoxInfo.getItem("dBackup"))

BoxInfo.setMutableItem("SeekStatePlay", False)
BoxInfo.setMutableItem("StatePlayPause", False)
BoxInfo.setMutableItem("StandbyState", False)
BoxInfo.setMutableItem("FastChannelChange", False)
BoxInfo.setMutableItem("FCCactive", False)

BoxInfo.setItem("CommonInterface", eDVBCIInterfaces.getInstance().getNumOfSlots())
BoxInfo.setItem("CommonInterfaceCIDelay", fileCheck("/proc/stb/tsmux/rmx_delay"))
for ciSlot in range(BoxInfo.getItem("CommonInterface")):
	BoxInfo.setItem(f"CI{ciSlot}SupportsHighBitrates", fileCheck(f"/proc/stb/tsmux/ci{ciSlot}_tsclk"))
	BoxInfo.setItem(f"CI{ciSlot}RelevantPidsRoutingSupport", fileCheck(f"/proc/stb/tsmux/ci{ciSlot}_relevant_pids_routing"))

# Network services.
BoxInfo.setItem("inadyn", exists("/etc/init.d/inadyn-mt"))
BoxInfo.setItem("minidlna", exists("/etc/init.d/minidlna"))
BoxInfo.setItem("ushare", exists("/etc/init.d/ushare"))
BoxInfo.setItem("nfsserver", exists("/etc/init.d/nfsserver"))
BoxInfo.setItem("samba", exists("/etc/init.d/samba"))
BoxInfo.setItem("zerotier", exists("/etc/init.d/zerotier"))

# AI
BoxInfo.setItem("AISubs", exists("/etc/init.d/aisocket"))

BoxInfo.setItem("CanDescrambleInStandby", any(x in fileReadLine("/proc/stb/tsmux/ci0_input_choices", default="", source=MODULE_NAME) for x in ("PVR", "DVR0")))

BoxInfo.setItem("CanOfflineDecode", MODEL in ("hd51", "h7", "h17", "et10000", "et8000", "hd2400", "vs1500", "8100s"))

BoxInfo.setItem("servicehisilicon", BoxInfo.getItem("mediaservice") == "servicehisilicon" and isPluginInstalled("ServiceHisilicon"))

updateSysSoftCam()
