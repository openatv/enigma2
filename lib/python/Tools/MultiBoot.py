from datetime import datetime
from glob import glob
from hashlib import md5
from os import listdir, mkdir, rename, rmdir, stat, unlink
from os.path import basename, exists, isdir, isfile, islink, join, realpath
from re import search
from struct import calcsize, error, pack, unpack
from tempfile import mkdtemp

# NOTE: This module must not import from SystemInfo.py as this module is
# used to populate BoxInfo / SystemInfo and will create a boot loop!
#
from Components.Console import Console
from Tools.Directories import SCOPE_CONFIG, copyfile, fileHas, fileReadLine, fileReadLines, fileWriteLines, resolveFilename

MODULE_NAME = __name__.split(".")[-1]

MOUNT = "/bin/mount"
UMOUNT = "/bin/umount"
REMOVE = "/bin/rm"
PREFIX = "MultiBoot_"
COMMAND_FILE = "cmdline.txt"
DUAL_BOOT_FILE = "/dev/block/by-name/flag"
DREAM_BOOT_FILE = "/data/bootconfig.txt"
STARTUP_FILE = "STARTUP"
STARTUP_ONCE = "STARTUP_ONCE"
STARTUP_TEMPLATE = "STARTUP_*"
STARTUP_ANDROID = "STARTUP_ANDROID"
STARTUP_ANDROID_LINUXSE = "STARTUP_ANDROID_LINUXSE"
STARTUP_RECOVERY = "STARTUP_RECOVERY"
STARTUP_FLASH = "STARTUP_FLASH"
STARTUP_BOXMODE = "BOXMODE"  # This is known as bootCode in this code.
BOOT_DEVICE_LIST = ("/dev/mmcblk0p1", "/dev/mmcblk1p1", "/dev/mmcblk0p3", "/dev/mmcblk0p4", "/dev/mtdblock2", "/dev/block/by-name/bootoptions", "/dev/block/by-name/others", "/dev/block/by-name/startup")
BOOT_DEVICE_LIST_VUPLUS = ("/dev/mmcblk0p4", "/dev/mmcblk0p7", "/dev/mmcblk0p9")  # Kexec kernel Vu+ MultiBoot.


# STARTUP
# STARTUP_LINUX_1_BOXMODE_1
# boot emmcflash0.linuxkernel 'root=/dev/mmcblk0p3 rootsubdir=linuxrootfs1 kernel=/dev/mmcblk0p2 rw rootwait h7_4.boxmode=1'
# STARTUP_LINUX_2_BOXMODE_1
# boot emmcflash0.linuxkernel2 'root=/dev/mmcblk0p8 rootsubdir=linuxrootfs2 kernel=/dev/mmcblk0p4 rw rootwait h7_4.boxmode=1'
# STARTUP_LINUX_3_BOXMODE_1
# boot emmcflash0.linuxkernel3 'root=/dev/mmcblk0p8 rootsubdir=linuxrootfs3 kernel=/dev/mmcblk0p5 rw rootwait h7_4.boxmode=1'
# STARTUP_LINUX_4_BOXMODE_1
# boot emmcflash0.linuxkernel4 'root=/dev/mmcblk0p8 rootsubdir=linuxrootfs4 kernel=/dev/mmcblk0p6 rw rootwait h7_4.boxmode=1'
# STARTUP_LINUX_1_BOXMODE_12
# boot emmcflash0.linuxkernel 'brcm_cma=520M@248M brcm_cma=192M@768M root=/dev/mmcblk0p3 rootsubdir=linuxrootfs1 kernel=/dev/mmcblk0p2 rw rootwait h7_4.boxmode=12'
# STARTUP_LINUX_2_BOXMODE_12
# boot emmcflash0.linuxkernel2 'brcm_cma=520M@248M brcm_cma=192M@768M root=/dev/mmcblk0p8 rootsubdir=linuxrootfs2 kernel=/dev/mmcblk0p4 rw rootwait h7_4.boxmode=12'
# STARTUP_LINUX_3_BOXMODE_12
# boot emmcflash0.linuxkernel3 'brcm_cma=520M@248M brcm_cma=192M@768M root=/dev/mmcblk0p8 rootsubdir=linuxrootfs3 kernel=/dev/mmcblk0p5 rw rootwait h7_4.boxmode=12'
# STARTUP_LINUX_4_BOXMODE_12
# boot emmcflash0.linuxkernel4 'brcm_cma=520M@248M brcm_cma=192M@768M root=/dev/mmcblk0p8 rootsubdir=linuxrootfs4 kernel=/dev/mmcblk0p6 rw rootwait h7_4.boxmode=12'
#
# STARTUP
# STARTUP_1
# boot emmcflash0.kernel1: 'root=/dev/mmcblk0p5 rootwait rw rootflags=data=journal libata.force=1:3.0G,2:3.0G,3:3.0G coherent_poll=2M vmalloc=525m bmem=529m@491m bmem=608m@2464m'
# STARTUP_2
# boot emmcflash0.kernel2: 'root=/dev/mmcblk0p7 rootwait rw rootflags=data=journal libata.force=1:3.0G,2:3.0G,3:3.0G coherent_poll=2M vmalloc=525m bmem=529m@491m bmem=608m@2464m'
# STARTUP_3
# boot emmcflash0.kernel3: 'root=/dev/mmcblk0p9 rootwait rw rootflags=data=journal libata.force=1:3.0G,2:3.0G,3:3.0G coherent_poll=2M vmalloc=525m bmem=529m@491m bmem=608m@2464m'
#
# STARTUP (sfx6008)
# boot internalflash0.linuxkernel1 'ubi.mtd=12 root=ubi0:ubifs rootsubdir=linuxrootfs1 rootfstype=ubifs kernel=/dev/mtd10 userdataroot=/dev/mtd12 userdatasubdir=userdata1 mtdparts=hinand:1M(boot),1M(bootargs),1M(bootoptions),1M(baseparam),1M(pqparam),1M(logo),1M(deviceinfo),1M(softwareinfo),1M(loaderdb),16M(loader),6M(linuxkernel1),6M(linuxkernel2),-(userdata)'
#
# /sys/firmware/devicetree/base/chosen/bootargs
# console=ttyAMA0,115200 ubi.mtd=12 root=ubi0:ubifs rootsubdir=linuxrootfs1 rootfstype=ubifs kernel=/dev/mtd10 userdataroot=/dev/mtd12 userdatasubdir=userdata1 mtdparts=hinand:1M(boot),1M(bootargs),1M(bootoptions),1M(baseparam),1M(pqparam),1M(logo),1M(deviceinfo),1M(softwareinfo),1M(loaderdb),16M(loader),6M(linuxkernel1),6M(linuxkernel2),-(userdata) mem=512M mmz=ddr,0,0,160M vmalloc=500M MACHINEBUILD=sfx6008 OEM=octagon MODEL=sfx6008
#
# root=/dev/mmcblk0p3 rootsubdir=linuxrootfs1 kernel=/dev/mmcblk0p2 rw rootwait h7_4.boxmode=1
#
class MultiBootClass():
	def __init__(self):
		print("[MultiBoot] MultiBoot is initializing.")
		lines = []
		lines = fileReadLines(resolveFilename(SCOPE_CONFIG, "settings"), default=lines, source=MODULE_NAME)
		self.debugMode = "config.crash.debugMultiBoot=True" in lines
		self.bootArgs = fileReadLine("/sys/firmware/devicetree/base/chosen/bootargs", default="", source=MODULE_NAME)
		self.console = Console()
		self.loadMultiBoot()

	def loadMultiBoot(self):
		self.bootDevice, self.startupCmdLine = self.loadBootDevice()
		self.bootSlots, self.bootSlotsKeys = self.loadBootSlots()
		if exists(DUAL_BOOT_FILE):
			try:
				with open(DUAL_BOOT_FILE, "rb") as fd:
					structFormat = "B"
					flag = fd.read(calcsize(structFormat))
					slot = unpack(structFormat, flag)
					self.bootSlot = str(slot[0])
					self.bootCode = ""
			except OSError as err:
				print(f"MultiBoot] Error {err.errno}: Unable to read dual boot file '{DUAL_BOOT_FILE}'!  ({err.strerror})")
				self.bootSlot = None
				self.bootCode = ""
			except error as err:
				print(f"MultiBoot] Unable to interpret dual boot file '{DUAL_BOOT_FILE}' data!  ({err})")
		else:
			self.bootSlot, self.bootCode = self.loadCurrentSlotAndBootCodes()
		sharedKernel = self.bootSlot and any("kernelpolicy=slot1" in x.split() for x in self.bootSlots.get(self.bootSlot, {}).get("cmdline", {}).values())
		if exists(DREAM_BOOT_FILE) and sharedKernel:
			self.updateDreamBootSection(self.bootSlot)
		elif exists(DREAM_BOOT_FILE) and self.canMultiBoot():
			runningRoot = None
			for token in fileReadLine("/proc/cmdline", default="", source=MODULE_NAME).split():
				if token.startswith("root="):
					runningRoot = token[5:]
					break
			if runningRoot:
				for slotCode, slot in self.bootSlots.items():
					if slot.get("device") == runningRoot:
						self.bootSlot = slotCode
						break
			self.syncStartupFileFromBootSlot()
			self._syncDreamBootDefault()
			if self.bootSlot:
				self.updateDreamBootSection(self.bootSlot)

	def syncStartupFileFromBootSlot(self):
		# Embedded bootmanager picks the slot without updating /data/STARTUP, so copy STARTUP_<N> over /data/STARTUP here.
		if not self.bootDevice or not self.bootSlot:
			return
		bootSlot = self.bootSlots.get(self.bootSlot)
		if not bootSlot:
			return
		cmdLine = bootSlot.get("cmdline", {}).get(self.bootCode)
		startupName = bootSlot.get("startupfile", {}).get(self.bootCode)
		if not cmdLine or not startupName or cmdLine == self.startupCmdLine:
			return
		tempDir = mkdtemp(prefix=PREFIX)
		self.console.ePopen([MOUNT, MOUNT, self.bootDevice, tempDir])
		try:
			src = join(tempDir, startupName)
			dst = join(tempDir, STARTUP_FILE)
			if isfile(src):
				copyfile(src, dst)
				self.startupCmdLine = cmdLine
				print(f"[MultiBoot] Synced '{STARTUP_FILE}' to '{startupName}' to match '/proc/cmdline'.")
		finally:
			self.console.ePopen([UMOUNT, UMOUNT, tempDir])
			rmdir(tempDir)

	def _syncDreamBootDefault(self):
		# Align /data/bootconfig.txt's default= with the running slot so a plain reboot (no embedded menu) stays in the same slot.
		if not self.bootSlot:
			return
		sectionIdx = self.getDreamBootSectionIndex(self.bootSlot)
		if sectionIdx is None:
			return
		current = None
		with open(DREAM_BOOT_FILE, "r") as fd:
			for line in fd:
				if line.startswith("default="):
					try:
						current = int(line.strip().split("=")[1])
					except (ValueError, IndexError):
						pass
					break
		if current != sectionIdx:
			self._writeDreamBoot(defaultIdx=sectionIdx)

	def getDreamBootSectionName(self, slotCode):
		# Build the "<displaydistro> <imgversion> (<compiledate>)" string for the bootmanager menu.
		slot = self.bootSlots.get(slotCode) if slotCode else None
		if not slot:
			return None
		device = slot.get("device")
		if not device or slotCode in ("R", "A", "L", "F"):
			return None
		rootSubdir = slot.get("rootsubdir") or ""
		tempDir = mkdtemp(prefix=PREFIX)
		opts = ["-t", "ubifs"] if slot.get("ubi") else []
		self.console.ePopen([MOUNT, MOUNT] + opts + [device, tempDir])
		try:
			imageDir = join(tempDir, rootSubdir) if rootSubdir else tempDir
			name = self._readSectionNameFromImageDir(imageDir, slotCode)
		finally:
			self.console.ePopen([UMOUNT, UMOUNT, tempDir])
			rmdir(tempDir)
		return name

	def _readSectionNameFromImageDir(self, imageDir, slotCode):
		if slotCode in ("R", "A", "L", "F"):
			return None
		# Same detection as the image list, so the boot menu shows the same name.
		if isfile(join(imageDir, "usr/lib/enigma.info")):
			name = self._formatSlotName(self.readSlotInfo(join(imageDir, "usr/lib/enigma.info")))
			if name:
				return name
		elif isfile(join(imageDir, "etc/image-version")):
			return self._versionFileName(imageDir)[0]
		elif isfile(join(imageDir, "usr/bin/enigma2")):
			return self._enigmaBinaryName(imageDir)[0]
		if slotCode and slotCode.isdecimal():
			return f"BuildIn Slot {slotCode}"
		return None

	def updateDreamBootSection(self, slotCode, setDefault=False, sectionName=None):
		sectionIdx = self.getDreamBootSectionIndex(slotCode)
		if sectionIdx is None and setDefault:
			if slotCode.isdecimal():
				sectionIdx = int(slotCode) - 1
			elif slotCode == "R":
				cmd_count = sum(1 for _ in self._iterDreamBootSections())
				if cmd_count:
					sectionIdx = cmd_count - 1
		if sectionIdx is None:
			return
		if sectionName is None:
			sectionName = self.getDreamBootSectionName(slotCode)
		sectionUpdates = {sectionIdx: sectionName} if sectionName else None
		self._writeDreamBoot(defaultIdx=sectionIdx if setDefault else None, sectionUpdates=sectionUpdates)

	def getDreamBootSectionIndex(self, slotCode):
		# Match by root partition (or 'recovery' for slotCode R) — section order is not fixed.
		slot = self.bootSlots.get(slotCode, {})
		rootSubDir = slot.get("rootsubdir")
		commands = slot.get("cmdline", {}).values()
		if rootSubDir and any("kernelpolicy=slot1" in x.split() for x in commands):
			# Shared-root systems keep the same bootconfig.txt format as Dream.
			rootArgs = {x for line in commands for x in line.split() if x.startswith("root=")}
			for sectionIndex, command in self._iterDreamBootSections():
				args = command[4:].split()
				if f"rootsubdir={rootSubDir}" in args and rootArgs.intersection(args):
					return sectionIndex
			return None
		isRecovery = slotCode == "R"
		targetPart = None
		isSdCard = False
		if not isRecovery:
			match = search(r"mmcblk(\d+)p(\d+)$", self.bootSlots.get(slotCode, {}).get("device", ""))
			if not match:
				return None
			isSdCard = match.group(1) == "1"
			targetPart = match.group(2)
		for cur, cmd in self._iterDreamBootSections():
			if isRecovery:
				if "recovery" in cmd.lower():
					return cur
			else:
				# Flash slots load from "mmc 1:<part>", SD card slots from "mmc 0:1" with the partition in the kernel name.
				match = search(r"/kernel(\d+)\.img", cmd) if isSdCard else search(r"\bmmc 1:(\d+)\b", cmd)
				if match and match.group(1) == targetPart:
					return cur
		return None

	def _iterDreamBootSections(self):
		# Yield (sectionIdx, cmdLine) for each [Section] / cmd= pair in DREAM_BOOT_FILE.
		if not exists(DREAM_BOOT_FILE):
			return
		cur = -1
		with open(DREAM_BOOT_FILE, "r") as fd:
			for line in fd:
				stripped = line.strip()
				if stripped.startswith("[") and stripped.endswith("]"):
					cur += 1
				elif stripped.startswith("cmd=") and cur >= 0:
					yield cur, stripped

	def _writeDreamBoot(self, defaultIdx=None, sectionUpdates=None):
		# Rewrite DREAM_BOOT_FILE; optionally set default= and rename [Section] headers via {idx: name}.
		if not exists(DREAM_BOOT_FILE):
			return
		sectionUpdates = sectionUpdates or {}
		with open(DREAM_BOOT_FILE, "r") as fd:
			lines = fd.readlines()
		out, cur = [], -1
		for line in lines:
			stripped = line.strip()
			if defaultIdx is not None and line.startswith("default="):
				line = f"default={defaultIdx}\n"
			elif stripped.startswith("[") and stripped.endswith("]"):
				cur += 1
				if cur in sectionUpdates:
					line = f"[{sectionUpdates[cur]}]\n"
			out.append(line)
		if out != lines:
			with open(DREAM_BOOT_FILE, "w") as fd:
				fd.writelines(out)

	def loadBootDevice(self):
		bootDeviceList = BOOT_DEVICE_LIST
		if fileHas("/proc/cmdline", "kexec=1"):
			bootDeviceList = BOOT_DEVICE_LIST_VUPLUS
		elif (model := fileReadLine("/proc/stb/info/model", default="", source=MODULE_NAME)) in ("gtcombo", "gtxcombo", "amlx3sd", "amlx4sd", "amlgxlsd", "abcomtwo", "xsariusq8"):
			if model == "gtcombo" and not fileHas("/proc/cmdline", "gtx.emmc=1"):
				return None, None  # The standalone C20 SD image has no internal slots.
			bootOptions = "/dev/block/by-name/bootoptions"
			bootDeviceList = (bootOptions, *(x for x in bootDeviceList if x != bootOptions))
		elif model in ("wetekplay2", "wetekhub"):
			# The SD card and the eMMC can both carry STARTUP files. Take the boot partition (p1) of the disk with the running root first.
			bootDevice = self.getWetekBootDevice()
			if bootDevice:
				bootDeviceList = (bootDevice, *(x for x in bootDeviceList if x != bootDevice))
		for device in bootDeviceList:
			bootDevice = None
			startupCmdLine = None
			if exists(device):
				tempDir = mkdtemp(prefix=PREFIX)
				self.console.ePopen([MOUNT, MOUNT, device, tempDir])
				cmdFile = join(tempDir, COMMAND_FILE)
				startupFile = join(tempDir, STARTUP_FILE)
				if isfile(cmdFile) or isfile(startupFile):
					file = cmdFile if isfile(cmdFile) else startupFile
					startupCmdLine = " ".join(x.strip() for x in fileReadLines(file, default=[], source=MODULE_NAME) if x.strip())
					bootDevice = self.resolveDevice(device)
				self.console.ePopen([UMOUNT, UMOUNT, tempDir])
				rmdir(tempDir)
			if bootDevice:
				print(f"[MultiBoot] Startup device identified as '{device}'.")
			if startupCmdLine:
				print(f"[MultiBoot] Startup command line '{startupCmdLine}'.")
				break
		return bootDevice, startupCmdLine

	def getWetekBootDevice(self):  # Returns None on failure.
		for token in fileReadLine("/proc/cmdline", default="", source=MODULE_NAME).split():
			if token.startswith("root=UUID="):
				device = self.getUUIDtoDevice(token[5:])
				match = search(r"^(/dev/mmcblk\d+)p\d+$", device or "")
				return f"{match.group(1)}p1" if match else None
		return None

	def loadBootSlots(self):
		def saveKernel(bootSlots, slotCode, kernel):
			value = bootSlots[slotCode].get("kernel")
			if value is None:
				bootSlots[slotCode]["kernel"] = kernel
			elif value != kernel:
				print(f"[MultiBoot] Error: Inconsistent kernels found for slot '{slotCode}'!  ('{value}' != '{kernel}')")

		bootSlots = {}
		bootSlotsKeys = []
		if self.bootDevice:
			tempDir = mkdtemp(prefix=PREFIX)
			self.console.ePopen([MOUNT, MOUNT, self.bootDevice, tempDir])
			for path in sorted(glob(join(tempDir, STARTUP_TEMPLATE))):
				file = basename(path)
				if "DISABLE" in file:
					if self.debugMode:
						print(f"[MultiBoot] Skipping disabled boot file '{file}'.")
					continue
				elif file == STARTUP_ANDROID:
					bootCode = ""
					slotCode = "A"
				elif file == STARTUP_ANDROID_LINUXSE:
					bootCode = ""
					slotCode = "L"
				elif file == STARTUP_RECOVERY:
					bootCode = ""
					slotCode = "R"
				elif file == STARTUP_FLASH:
					bootCode = ""
					slotCode = "F"
				elif STARTUP_BOXMODE in file:
					parts = file.rsplit("_", 3)
					bootCode = parts[3]
					slotCode = parts[1]
				else:
					bootCode = ""
					slotCode = file.rsplit("_", 1)[1]
				if self.debugMode:
					print(f"[MultiBoot] Processing boot file '{file}' as slot code '{slotCode if slotCode else ""}', boot mode '{bootCode if bootCode else ""}'.")
				if slotCode:
					line = " ".join(x.strip() for x in fileReadLines(path, default=[], source=MODULE_NAME) if x.strip())
					if "root=" in line:
						# print("[MultiBoot] loadBootSlots DEBUG: 'root=' found.")
						device = self.getParam(line, "root")
						if "UUID=" in device:
							uuidDevice = self.getUUIDtoDevice(device)
							# print(f"[MultiBoot] loadBootSlots DEBUG: 'UUID=' found for device '{uuidDevice}'.")
							if uuidDevice:
								device = uuidDevice
						if exists(device) or device in ("ubi0:ubifs", "ubi0:rootfs", "ubi0:dreambox-rootfs"):
							if slotCode not in bootSlots:
								bootSlots[slotCode] = {}
								# print(f"[MultiBoot] Root dictionary entry in slot '{slotCode}' created.")
							value = bootSlots[slotCode].get("device")
							if value is None:
								bootSlots[slotCode]["device"] = device
							elif value != device:
								print(f"[MultiBoot] Error: Inconsistent root devices found for slot '{slotCode}'!  ('{value}' != '{device}')")
							value = bootSlots[slotCode].get("bootCodes")
							if value is None:
								bootSlots[slotCode]["bootCodes"] = [bootCode]
							else:
								bootSlots[slotCode]["bootCodes"].append(bootCode)
							value = bootSlots[slotCode].get("startupfile")
							if value is None:
								bootSlots[slotCode]["startupfile"] = {}
							bootSlots[slotCode]["startupfile"][bootCode] = file
							value = bootSlots[slotCode].get("cmdline")
							if value is None:
								bootSlots[slotCode]["cmdline"] = {}
							bootSlots[slotCode]["cmdline"][bootCode] = line
							if "ubi.mtd=" in line:
								bootSlots[slotCode]["ubi"] = True
							if "UUID=" in line:
								bootSlots[slotCode]["uuid"] = True
							if "rescuemode" in line:
								bootSlots[slotCode]["rootsubdir"] = "rescue"
							bootDevice = [x for x in ("sda", "sdb", "sdc", "sdd") if x in line]
							if "rootsubdir" in line:
								bootSlots[slotCode]["kernel"] = self.getParam(line, "kernel")
								bootSlots[slotCode]["rootsubdir"] = self.getParam(line, "rootsubdir")
							elif "flash=1" in line:
								bootSlots[slotCode]["kernel"] = self.getParam(line, "kernel")
								bootSlots[slotCode]["rootfs"] = self.getParam(line, "root")
							elif bootDevice:
								device = bootDevice[0]
								saveKernel(bootSlots, slotCode, f"/dev/{device}{line.split(device, 1)[1].split(" ", 1)[0]}")
							else:
								parts = device.split("p")
								saveKernel(bootSlots, slotCode, f"{parts[0]}p{int(parts[1]) - 1}")
					elif "bootcmd=" in line or " recovery " in line:
						# print("[MultiBoot] loadBootSlots DEBUG: 'bootcmd=' or ' recovery ' text found.")
						if slotCode not in bootSlots:
							bootSlots[slotCode] = {}
							# print(f"[MultiBoot] Boot Command/Recovery dictionary entry in slot '{slotCode}' created.")
						value = bootSlots[slotCode].get("bootCodes")
						if value is None:
							bootSlots[slotCode]["bootCodes"] = [bootCode]
						else:
							bootSlots[slotCode]["bootCodes"].append(bootCode)
						value = bootSlots[slotCode].get("startupfile")
						if value is None:
							bootSlots[slotCode]["startupfile"] = {}
						bootSlots[slotCode]["startupfile"][bootCode] = file
						value = bootSlots[slotCode].get("cmdline")
						if value is None:
							bootSlots[slotCode]["cmdline"] = {}
						bootSlots[slotCode]["cmdline"][bootCode] = line
					else:
						print(f"[MultiBoot] Error: Slot can't be identified.  ({line})")
				else:
					print(f"[MultiBoot] Error: Slot code can not be determined from '{file}'!")
			self.console.ePopen([UMOUNT, UMOUNT, tempDir])
			rmdir(tempDir)
			bootSlotsKeys = sorted(bootSlots.keys())
			if self.debugMode:
				for slotCode in bootSlotsKeys:
					# print(f"[MultiBoot] loadBootSlots DEBUG: Boot slot '{slotCode}': {bootSlots[slotCode]}")
					print(f"[MultiBoot] Slot '{slotCode}':")
					modes = bootSlots[slotCode].get("bootCodes")
					if modes and modes != [""]:
						print(f"[MultiBoot]     Boot modes: '{"', '".join(modes)}'.")
					startupFile = bootSlots[slotCode].get("startupfile")
					if startupFile:
						if isinstance(startupFile, dict):
							if "" in startupFile:
								print(f"[MultiBoot]     Startup file: '{startupFile[""]}'.")
							else:
								print("[MultiBoot]     Startup files:")
								for key in sorted(startupFile.keys()):
									print(f"[MultiBoot]         Mode '{key}': '{startupFile[key]}'.")
						else:
							print(f"[MultiBoot]     Startup file: '{startupFile}'.")
					commandLine = bootSlots[slotCode].get("cmdline")
					if commandLine:
						if isinstance(commandLine, dict):
							if "" in startupFile:
								print(f"[MultiBoot]     Command line: '{startupFile[""]}'.")
							else:
								print("[MultiBoot]     Command lines:")
								for key in sorted(commandLine.keys()):
									print(f"[MultiBoot]         Mode '{key}': '{commandLine[key]}'.")
						else:
							print(f"[MultiBoot]     Command line: '{startupFile}'.")
					print(f"[MultiBoot]     Kernel device: '{bootSlots[slotCode].get("kernel", "Unknown")}'.")
					print(f"[MultiBoot]     Root device: '{bootSlots[slotCode].get("device", "Unknown")}'.")
					print(f"[MultiBoot]     Root directory: '{bootSlots[slotCode].get("rootsubdir", "Unknown")}'.")
					print(f"[MultiBoot]     UBI device: '{"Yes" if bootSlots[slotCode].get("ubi", False) else "No"}'.")
					print(f"[MultiBoot]     UUID device: '{"Yes" if bootSlots[slotCode].get("uuid", False) else "No"}'.")
				print(f"[MultiBoot] {len(bootSlots)} boot slots detected.")
		return bootSlots, bootSlotsKeys

	def getParam(self, line, param):
		return line.replace("userdataroot", "rootuserdata").rsplit(f"{param}=", 1)[1].split(" ", 1)[0]

	def getUUIDtoDevice(self, UUID):  # Returns None on failure.
		if UUID.startswith("UUID="):  # Remove the "UUID=" from startup files that have it.
			UUID = UUID[5:]
		result = None
		for file in listdir("/dev/uuid"):
			if fileReadLine(join("/dev/uuid", file)) == UUID:
				result = f"/dev/{file}"
				break
		return result

	def loadCurrentSlotAndBootCodes(self):
		if self.bootSlots and self.bootSlotsKeys:
			for slotCode in self.bootSlotsKeys:
				cmdLines = self.bootSlots[slotCode]["cmdline"]
				bootCodes = sorted(self.bootSlots[slotCode]["cmdline"].keys())
				for bootCode in bootCodes:
					if cmdLines[bootCode] == self.startupCmdLine:
						if self.debugMode:
							print(f"[MultiBoot] Startup slot code is '{slotCode}' and boot mode is '{bootCode if bootCode else ""}'.")
						return slotCode, bootCode
		return None, ""

	def canMultiBoot(self):
		if not self.bootSlots:
			return False
		if exists(DREAM_BOOT_FILE):
			if fileHas("/proc/cmdline", "root=/dev/mmcblk1p") and not exists("/dev/disk/by-label/DREAMCARD"):
				return False
		return True

	def getBootDevice(self):
		return self.bootDevice

	def getBootSlots(self):
		return self.bootSlots

	def getCurrentSlotAndBootCodes(self):
		return self.bootSlot, self.bootCode

	def getCurrentSlotCode(self):
		return self.bootSlot

	def getCurrentBootMode(self):
		return self.bootCode

	def hasRecovery(self):
		return "R" in self.bootSlots

	def getBootCodeDescription(self, bootCode=None):
		bootCodeDescriptions = {
			"": _("Normal: No boot modes required."),
			"1": _("Mode 1: Supports Kodi but PiP may not work"),
			"12": _("Mode 12: Supports PiP but Kodi may not work")
		}
		if bootCode is None:
			return bootCodeDescriptions
		return bootCodeDescriptions.get(bootCode, "")

	def getStartupFile(self, slotCode=None):
		slotCode = slotCode if slotCode in self.bootSlots else self.bootSlot
		return self.bootSlots.get(slotCode, {}).get("startupfile", {}).get(self.bootCode)

	def hasRootSubdir(self, slotCode=None):
		if slotCode is None:
			slotCode = slotCode if slotCode in self.bootSlots else self.bootSlot
		return "rootsubdir" in self.bootSlots[slotCode]

	def getSlotImageList(self, callback):
		if getattr(self, "slotScanRunning", False):
			self.slotScanCallbacks.append(callback)
			return
		self.imageList = {}
		self.slotScanRunning = True
		self.slotScanCallbacks = [callback]
		self.slotScanError = None
		self.slotCodes = self.bootSlotsKeys[:]
		if self.bootSlots:
			try:
				self.tempDir = realpath(mkdtemp(prefix=PREFIX))
			except OSError as err:
				self.completeSlotScan(f"Unable to create the temporary directory: {err}")
				return
			self.findSlot()
		else:
			self.completeSlotScan()

	def isSlotMounted(self):
		# ismount() misses same-filesystem mounts. The scan's tempDir is already
		# canonical, so only the mount-table escape sequences need decoding here.
		for filename, field, minimumFields in (("/proc/self/mountinfo", 4, 10), ("/proc/mounts", 1, 6)):
			try:
				with open(filename) as fd:
					foundEntry = False
					for line in fd:
						fields = line.split()
						if len(fields) < minimumFields:
							raise ValueError("Incomplete mount table entry")
						foundEntry = True
						mountpoint = fields[field]
						if "\\" in mountpoint:
							mountpoint = mountpoint.replace("\\040", " ").replace("\\011", "\t").replace("\\012", "\n").replace("\\134", "\\")
						if mountpoint == self.tempDir:
							return True
					if not foundEntry:
						raise ValueError("Empty mount table")
				return False
			except (OSError, UnicodeError, ValueError) as err:
				print(f"[MultiBoot] Unable to read '{filename}': {err}")
		return None  # An unknown mount state must not permit reuse or removal.

	def completeSlotScan(self, error=None):
		if not self.slotScanRunning:
			return
		if error:
			print(f"[MultiBoot] Slot scan aborted: {error}")
			self.slotScanError = error
			self.findSlot()  # Keep the remaining slots as unknown without mounting them.
			return
		self.slotScanRunning = False
		callbacks, imageList = self.slotScanCallbacks, self.imageList
		self.slotScanCallbacks = []
		for callback in callbacks:
			callback(imageList)

	def findSlot(self):  # Part of getSlotImageList().
		if self.slotCodes:
			self.slotCode = self.slotCodes.pop(0)
			hasMultiBootMTD = self.bootSlots[self.slotCode].get("ubi", False)
			self.imageList[self.slotCode] = {
				"ubi": hasMultiBootMTD,
				"bootCodes": self.bootSlots[self.slotCode].get("bootCodes", [""]),
				"device": self.bootSlots[self.slotCode].get("device", _("Unknown")),
				"devicelog": self.bootSlots[self.slotCode].get("device", "Unknown"),
				"imagename": _("Unknown"),
				"imagelogname": "Unknown",
				"root": self.bootSlots[self.slotCode].get("rootsubdir", _("Not required")),
				"rootlog": self.bootSlots[self.slotCode].get("rootsubdir", "Not required"),
				"status": "unknown"
			}
			if self.slotCode == "A":
				self.imageList[self.slotCode]["detection"] = "Found an Android slot"
				self.imageList[self.slotCode]["imagename"] = _("Android")
				self.imageList[self.slotCode]["imagelogname"] = "Android"
				self.imageList[self.slotCode]["status"] = "android"
				self.findSlot()
			elif self.slotCode == "L":
				self.imageList[self.slotCode]["detection"] = "Found an Android Linux SE slot"
				self.imageList[self.slotCode]["imagename"] = _("Android Linux SE")
				self.imageList[self.slotCode]["imagelogname"] = "Android Linux SE"
				self.imageList[self.slotCode]["status"] = "androidlinuxse"
				self.findSlot()
			elif self.slotCode == "R" and fileHas("/proc/cmdline", "kexec=1"):
				self.imageList[self.slotCode]["detection"] = "Found a Root Image slot"
				self.imageList[self.slotCode]["imagename"] = _("Root Image")
				self.imageList[self.slotCode]["imagelogname"] = "Root Image"
				self.imageList[self.slotCode]["status"] = "rootimage"
				self.findSlot()
			elif self.slotCode == "R":
				self.imageList[self.slotCode]["detection"] = "Found a Recovery slot"
				self.imageList[self.slotCode]["imagename"] = _("Recovery")
				self.imageList[self.slotCode]["imagelogname"] = "Recovery"
				self.imageList[self.slotCode]["status"] = "recovery"
				self.findSlot()
			elif self.slotCode == "F":
				self.imageList[self.slotCode]["detection"] = "Found a Flash Image slot"
				self.imageList[self.slotCode]["imagename"] = _("Flash")
				self.imageList[self.slotCode]["imagelogname"] = "Flash"
				self.imageList[self.slotCode]["status"] = "flash"
				self.findSlot()
			elif self.slotScanError:
				self.findSlot()
			elif self.bootSlots[self.slotCode].get("device"):
				self.device = self.bootSlots[self.slotCode]["device"]
				# print(f"[MultiBoot] DEBUG: Analyzing slot='{self.slotCode}' ({self.device}).")
				if hasMultiBootMTD:
					self.console.ePopen([MOUNT, MOUNT, "-t", "ubifs", self.device, self.tempDir], self.analyzeSlot)
				else:
					self.console.ePopen([MOUNT, MOUNT, self.device, self.tempDir], self.analyzeSlot)
			else:
				self.imageList[self.slotCode]["detection"] = "Found an unexpected/ill-defined slot"
				self.imageList[self.slotCode]["imagename"] = _("Unknown")
				self.imageList[self.slotCode]["imagelogname"] = "Unknown"
				self.imageList[self.slotCode]["status"] = "unknown"
				self.findSlot()
		else:
			if not self.slotScanError:
				try:
					rmdir(self.tempDir)
				except OSError as err:
					self.completeSlotScan(f"Unable to remove temporary directory '{self.tempDir}': {err}")
					return
			if self.debugMode:
				for slotCode in sorted(self.imageList.keys()):
					# print(f"[MultiBoot] findSlot DEBUG: Image slot '{slotCode}': {self.imageList[slotCode]}")
					print(f"[MultiBoot] Slot '{slotCode}' content: '{self.imageList[slotCode].get("imagelogname", "Unknown")}'.")
					print(f"[MultiBoot]     Device: '{self.imageList[slotCode].get("devicelog", "Unknown")}'.")
					print(f"[MultiBoot]     Root: '{self.imageList[slotCode].get("rootlog", "Unknown")}'.")
					print(f"[MultiBoot]     Detection: '{self.imageList[slotCode].get("detection", "Unknown")}'.")
					print(f"[MultiBoot]     Status: '{self.imageList[slotCode].get("status", "Unknown").capitalize()}'.")
					modes = self.imageList[slotCode].get("bootCodes")
					if modes and modes != [""]:
						print(f"[MultiBoot]     Boot modes: '{"', '".join(modes)}'.")
					print(f"[MultiBoot]     UBI device: '{"Yes" if self.imageList[slotCode].get("ubi", False) else "No"}'.")
					print(f"[MultiBoot]     UUID device: '{"Yes" if self.imageList[slotCode].get("uuid", False) else "No"}'.")
				print(f"[MultiBoot] {len(self.imageList)} boot slots detected.")
			self.completeSlotScan()

	def analyzeSlot(self, data, retVal, extraArgs):  # Part of getSlotImageList().
		if retVal:
			print(f"[MultiBoot] Error {retVal}: Unable to mount slot '{self.slotCode}' ({self.device}) for analysis: {data.strip()}")
			self.imageList[self.slotCode]["detection"] = f"Error {retVal}: Unable to mount slot '{self.slotCode}' ({self.device}) for analysis"
			self.imageList[self.slotCode]["imagename"] = _("Inaccessible")
			self.imageList[self.slotCode]["imagelogname"] = "Inaccessible"
			self.imageList[self.slotCode]["status"] = "unknown"
		else:
			rootDir = self.bootSlots[self.slotCode].get("rootsubdir")
			imageDir = join(self.tempDir, rootDir) if rootDir else self.tempDir
			infoFile = join(imageDir, "usr/lib/enigma.info")
			versionFile = join(imageDir, "etc/image-version")
			if isfile(infoFile):
				info = self.readSlotInfo(infoFile)
				name = self._formatSlotName(info)
				self.imageList[self.slotCode]["detection"] = "Found an enigma information file"
				self.imageList[self.slotCode]["imagename"] = name
				self.imageList[self.slotCode]["imagelogname"] = name
				self.imageList[self.slotCode]["displaydistro"] = info.get("displaydistro") or info.get("distro") or ""
				self.imageList[self.slotCode]["imgversion"] = info.get("imgversion") or ""
				self.imageList[self.slotCode]["imagefs"] = info.get("imagefs") or ""
				self.imageList[self.slotCode]["rootfile"] = info.get("rootfile") or ""
				self.imageList[self.slotCode]["smallflash"] = bool(info.get("smallflash", False))
				self.imageList[self.slotCode]["smallboxmultiboot"] = bool(info.get("smallboxmultiboot", False))
				self.imageList[self.slotCode]["compiledate"] = str(info.get("compiledate", ""))
				self.imageList[self.slotCode]["status"] = "active"
			elif isfile(versionFile):
				name, compileDate = self._versionFileName(imageDir)
				self.imageList[self.slotCode]["compiledate"] = compileDate
				self.imageList[self.slotCode]["detection"] = "Found an image version file"
				self.imageList[self.slotCode]["imagename"] = name
				self.imageList[self.slotCode]["imagelogname"] = name
				self.imageList[self.slotCode]["status"] = "active"
			elif isfile(join(imageDir, "usr/bin/enigma2")):
				name, compileDate = self._enigmaBinaryName(imageDir)
				self.imageList[self.slotCode]["compiledate"] = compileDate
				self.imageList[self.slotCode]["detection"] = "Found an enigma2 binary file"
				self.imageList[self.slotCode]["imagename"] = name
				self.imageList[self.slotCode]["imagelogname"] = name
				self.imageList[self.slotCode]["status"] = "active"
			elif isfile(join(imageDir, "usr/bin/enigma2x.bin")):
				self.imageList[self.slotCode]["detection"] = "Found a disabled enigma2 binary file"
				self.imageList[self.slotCode]["imagename"] = _("Disabled")
				self.imageList[self.slotCode]["imagelogname"] = "Disabled"
				self.imageList[self.slotCode]["status"] = "hidden"
			else:
				self.imageList[self.slotCode]["detection"] = "Found no enigma files"
				self.imageList[self.slotCode]["imagename"] = _("Empty")
				self.imageList[self.slotCode]["imagelogname"] = "Empty"
				self.imageList[self.slotCode]["status"] = "empty"
		# A successful mount always needs an unmount; do not probe it with ismount().
		mounted = True if not retVal else self.isSlotMounted()
		if mounted is None:
			self.completeSlotScan(f"Unable to determine the mount state of '{self.tempDir}' after mounting slot '{self.slotCode}' failed")
		elif mounted:
			self.console.ePopen((UMOUNT, UMOUNT, self.tempDir), self.finishSlot)
		else:
			self.findSlot()

	def finishSlot(self, data, retVal, extraArgs):  # Part of getSlotImageList().
		if retVal:
			self.completeSlotScan(f"Error {retVal}: Unable to unmount slot '{self.slotCode}' ({self.device}) at '{self.tempDir}': {data.strip()}")
		elif self.isSlotMounted() is not False:
			self.completeSlotScan(f"Unmount of slot '{self.slotCode}' at '{self.tempDir}' could not be confirmed")
		else:
			self.findSlot()

	def _versionFileName(self, imageDir):
		# Images without enigma.info, e.g. Newnigma2, describe themselves in etc/image-version.
		info = self.readSlotInfo(join(imageDir, "etc/image-version"))
		compileDate = self.getCompileDate(imageDir)
		version = str(info.get("version"))
		if "." not in version and "-" not in version and version.isdigit():
			version = f"{int(version[0:2])}.{version[2:3]}.{version[3:5]}" if len(version) == 17 else f"{int(version[0:2])}.{int(version[3:5])}"
		creator = info.get("creator")
		creator = creator.split()[0] if creator else "Unknown Creator"
		return f"{creator} {version} ({compileDate[0:4]}-{compileDate[4:6]}-{compileDate[6:8]})", compileDate

	def _enigmaBinaryName(self, imageDir):
		info = self.deriveSlotInfo(imageDir)
		compileDate = str(info.get("compiledate"))
		return f"{info.get("displaydistro", info.get("distro"))} {info.get("imgversion")} ({compileDate[0:4]}-{compileDate[4:6]}-{compileDate[6:8]})", compileDate

	def _formatSlotName(self, info):
		# Format the slot name "<displaydistro> <imgversion>[<revision>] (<compiledate>)" — single source for the UI and the bootmanager menu header.
		distro = info.get("displaydistro") or info.get("distro")
		if not distro:
			return None
		compileDate = str(info.get("compiledate", ""))
		revision = info.get("imgrevision")
		if revision is not None:
			revision = f".{revision:03d}" if info.get("distro") == "openvix" and isinstance(revision, int) else f" {revision}"
			revision = "" if revision.strip() == compileDate else revision
		else:
			revision = ""
		if len(compileDate) == 8 and compileDate.isdigit():
			compileDate = f"{compileDate[0:4]}-{compileDate[4:6]}-{compileDate[6:8]}"
		else:
			compileDate = ""
		version = info.get("imgversion") or ""
		base = f"{distro} {version}{revision}".rstrip()
		return f"{base} ({compileDate})" if compileDate else base

	def readSlotInfo(self, path):  # Part of analyzeSlot() within getSlotImageList().
		info = {}
		lines = fileReadLines(path, source=MODULE_NAME)
		if lines:
			if self.checkChecksum(lines):
				print("[MultiBoot] WARNING: Enigma information file found but checksum is incorrect!")
			for line in lines:
				if line.startswith("#") or line.strip() == "":
					continue
				if "=" in line:
					item, value = (x.strip() for x in line.split("=", 1))
					if item:
						info[item] = self.processValue(value)
		lines = fileReadLines(path.replace(".info", ".conf"), source=MODULE_NAME)
		if lines:
			for line in lines:
				if line.startswith("#") or line.strip() == "":
					continue
				if "=" in line:
					item, value = (x.strip() for x in line.split("=", 1))
					if item:
						if item in info:
							print(f"[MultiBoot] Note: Enigma information value '{item}' with value '{info[item]}' being overridden to '{value}'.")
						info[item] = self.processValue(value)
		return info

	def checkChecksum(self, lines):  # Part of readSlotInfo() within analyzeSlot() within getSlotImageList().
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

	def processValue(self, value):  # Part of readSlotInfo() within analyzeSlot() within getSlotImageList().
		valueTest = value.upper() if value else ""
		if value is None:
			pass
		elif (value.startswith("\"") or value.startswith("'")) and value.endswith(value[0]):
			value = value[1:-1]
		elif value.startswith("(") and value.endswith(")"):
			data = []
			for item in [x.strip() for x in value[1:-1].split(",")]:
				data.append(self.processValue(item))
			value = tuple(data)
		elif value.startswith("[") and value.endswith("]"):
			data = []
			for item in [x.strip() for x in value[1:-1].split(",")]:
				data.append(self.processValue(item))
			value = list(data)
		elif valueTest == "NONE":
			value = None
		elif valueTest in ("FALSE", "NO", "OFF", "DISABLED"):
			value = False
		elif valueTest in ("TRUE", "YES", "ON", "ENABLED"):
			value = True
		elif value.isdigit() or (value[0:1] in ("-", "+") and value[1:].isdigit()):
			value = int(value)
		elif valueTest.startswith("0X"):
			try:
				value = int(value, 16)
			except ValueError:
				pass
		elif valueTest.startswith("0O"):
			try:
				value = int(value, 8)
			except ValueError:
				pass
		elif valueTest.startswith("0B"):
			try:
				value = int(value, 2)
			except ValueError:
				pass
		else:
			try:
				value = float(value)
			except ValueError:
				pass
		return value

	def getCompileDate(self, path):
		statusfile = "var/lib/opkg/status"
		if exists(join(path, "var/lib/dpkg/status")):
			statusfile = "var/lib/dpkg/status"
		try:
			date = datetime.fromtimestamp(stat(join(path, statusfile)).st_mtime).strftime("%Y%m%d")
			if date.startswith("1970"):
				date = datetime.fromtimestamp(stat(join(path, "usr/share/bootlogo.mvi")).st_mtime).strftime("%Y%m%d")
			date = max(date, datetime.fromtimestamp(stat(join(path, "usr/bin/enigma2")).st_mtime).strftime("%Y%m%d"))
		except OSError:
			date = "00000000"
		return date

	def deriveSlotInfo(self, path):  # Part of analyzeSlot() within getSlotImageList().
		info = {}
		info["compiledate"] = self.getCompileDate(path)
		lines = fileReadLines(join(path, "etc/issue"), source=MODULE_NAME)
		if lines and "vuplus" not in lines[0] and len(lines) >= 2:
			data = lines[-2].strip()[:-6].split()
			info["distro"] = " ".join(data[:-1])
			info["displaydistro"] = {
				"beyonwiz": "Beyonwiz",
				"blackhole": "Black Hole",
				"egami": "EGAMI",
				"openatv": "OpenATV",
				"openbh": "OpenBH",
				"opendroid": "OpenDroid",
				"openeight": "OpenEight",
				"openhdf": "OpenHDF",
				"opennfr": "OpenNFR",
				"openpli": "OpenPLi",
				"openspa": "OpenSpa",
				"openvision": "Open Vision",
				"openvix": "OpenViX",
				"sif": "Sif",
				"teamblue": "teamBlue",
				"vti": "VTi"
			}.get(info["distro"].lower(), info["distro"].capitalize())
			info["imgversion"] = data[-1]
		else:
			info["distro"] = "Enigma2"
			info["displaydistro"] = "Enigma2"
			info["imgversion"] = "???"
		return info

	def activateSlot(self, slotCode, bootCode, callback):
		self.slotCode = slotCode
		self.bootCode = bootCode
		self.callback = callback
		self.tempDir = mkdtemp(prefix=PREFIX)
		self.console.ePopen([MOUNT, MOUNT, self.bootDevice, self.tempDir], self.bootDeviceMounted)

	def bootDeviceMounted(self, data, retVal, extraArgs):  # Part of activateSlot().
		if retVal:
			print(f"[MultiBoot] bootDeviceMounted Error {retVal}: Unable to mount boot device '{self.bootDevice}'!")
			self.callback(1)
		else:
			bootSlot = self.bootSlots[self.slotCode]
			startup = bootSlot["startupfile"][self.bootCode]
			if (fileHas("/proc/cmdline", "kexec=1") or self.bootSlots[self.slotCode].get("rootsubdir") == "rescue") and startup == STARTUP_RECOVERY:
				target = STARTUP_FILE
			else:
				target = STARTUP_ONCE if startup == STARTUP_RECOVERY else STARTUP_FILE
			if exists(DREAM_BOOT_FILE) and startup == STARTUP_RECOVERY:
				pass
			else:
				copyfile(join(self.tempDir, startup), join(self.tempDir, target))
			if exists(DUAL_BOOT_FILE):
				slot = self.slotCode if self.slotCode.isdecimal() else "0"
				with open(DUAL_BOOT_FILE, "wb") as fd:
					fd.write(pack("B", int(slot)))
			if exists(DREAM_BOOT_FILE):
				self.updateDreamBootSection(self.slotCode, setDefault=True)
			if self.debugMode:
				print(f"[MultiBoot] Installing '{startup}' as '{target}'.")
			self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self.bootDeviceUnmounted)

	def bootDeviceUnmounted(self, data, retVal, extraArgs):  # Part of activateSlot().
		if retVal:
			print(f"[MultiBoot] bootDeviceUnmounted Error {retVal}: Unable to mount boot device '{self.bootDevice}'!")
			self.callback(2)
		else:
			rmdir(self.tempDir)
			self.callback(0)

	def renameSlot(self, slotCode, newName, callback):
		# Override the slot's displaydistro/imgversion via <slot>/usr/lib/enigma.conf.
        # Empty newName drops those keys so the image's own enigma.info takes over again.
		if not self.bootSlots or slotCode not in self.bootSlots:
			callback(1)
			return
		device = self.bootSlots[slotCode].get("device")
		if not device:
			callback(1)
			return
		self.slotCode = slotCode
		self.newName = (newName or "").strip()
		self.callback = callback
		self.tempDir = mkdtemp(prefix=PREFIX)
		opts = ["-t", "ubifs"] if self.bootSlots[slotCode].get("ubi") else []
		self.console.ePopen([MOUNT, MOUNT] + opts + [device, self.tempDir], self._renameSlotMounted)

	def _renameSlotMounted(self, data, retVal, extraArgs):
		if retVal:
			rmdir(self.tempDir)
			self.callback(2)
			return
		rootSubdir = self.bootSlots[self.slotCode].get("rootsubdir") or ""
		imageDir = join(self.tempDir, rootSubdir) if rootSubdir else self.tempDir
		infoPath = join(imageDir, "usr/lib/enigma.info")
		confPath = join(imageDir, "usr/lib/enigma.conf")
		lines = fileReadLines(confPath, default=[], source=MODULE_NAME) or []
		stripped = [line.rstrip("\n") for line in lines]
		out = [line for line in stripped if not line.startswith(("displaydistro=", "imgversion="))]
		if self.newName:
			parts = self.newName.rsplit(" ", 1)
			distro, version = (parts[0], parts[1]) if len(parts) > 1 else (parts[0], "")
			out.append(f"displaydistro='{distro}'")
			out.append(f"imgversion='{version}'")
			if not isfile(infoPath):
				open(infoPath, "w").close()
				compiledate = (self.imageList.get(self.slotCode) or {}).get("compiledate") or ""
				if compiledate:
					out.append(f"compiledate='{compiledate}'")
		elif isfile(infoPath) and stat(infoPath).st_size == 0:
			out = [line for line in out if not line.startswith("compiledate=")]
			try:
				unlink(infoPath)
			except OSError:
				pass
		if out != stripped:
			fileWriteLines(confPath, out, source=MODULE_NAME)
		self._pendingSectionName = self._readSectionNameFromImageDir(imageDir, self.slotCode) if exists(DREAM_BOOT_FILE) else None
		self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self._renameSlotUnmounted)

	def _renameSlotUnmounted(self, data, retVal, extraArgs):
		rmdir(self.tempDir)
		if exists(DREAM_BOOT_FILE):
			self.updateDreamBootSection(self.slotCode, sectionName=self._pendingSectionName)
		self._pendingSectionName = None
		self.callback(0 if not retVal else 3)

	def emptySlot(self, slotCode, callback):
		self.manageSlot(slotCode, callback, self.hideSlot)

	def wipeSlot(self, slotCode, callback):
		if not self.bootSlots or slotCode == self.bootSlot or slotCode not in self.bootSlots:
			callback(1)
		else:
			self.manageSlot(slotCode, callback, self.wipeSlotMounted)

	def restoreSlot(self, slotCode, callback):
		self.manageSlot(slotCode, callback, self.revealSlot)

	def manageSlot(self, slotCode, callback, method):  # Part of emptySlot() and restoreSlot().
		if self.bootSlots:
			self.slotCode = slotCode
			self.callback = callback
			self.device = self.bootSlots[self.slotCode]["device"]
			self.tempDir = mkdtemp(prefix=PREFIX)
			if self.bootSlots[self.slotCode].get("ubi", False):
				self.console.ePopen([MOUNT, MOUNT, "-t", "ubifs", self.device, self.tempDir], method)
			else:
				self.console.ePopen([MOUNT, MOUNT, self.device, self.tempDir], method)
		else:
			self.callback(1)

	def hideSlot(self, data, retVal, extraArgs):  # Part of emptySlot().
		if retVal:
			print(f"[MultiBoot] hideSlot Error {retVal}: Unable to mount slot '{self.slotCode}' ({self.device})!")
			self.callback(2)
		else:
			rootDir = self.bootSlots[self.slotCode].get("rootsubdir")
			imageDir = join(self.tempDir, rootDir) if rootDir else self.tempDir
			if self.bootSlots[self.slotCode].get("ubi", False) or fileHas("/proc/cmdline", "kexec=1"):
				try:
					if isfile(join(imageDir, "usr/bin/enigma2")):
						self.console.ePopen([REMOVE, REMOVE, "-rf", imageDir])
					mkdir(imageDir)
				except OSError as err:
					print(f"[MultiBoot] hideSlot Error {err.errno}: Unable to wipe all files in slot '{self.slotCode}' ({self.device})!  ({err.strerror})")
			else:
				enigmaFile = ""  # This is in case the first join fails.
				try:
					enigmaFile = join(imageDir, "usr/bin/enigma2")
					if isfile(enigmaFile):
						rename(enigmaFile, f"{enigmaFile}x.bin")
					enigmaFile = join(imageDir, "usr/lib/enigma.info")
					if isfile(enigmaFile):
						rename(enigmaFile, f"{enigmaFile}x")
					enigmaFile = join(imageDir, "etc")
					if isdir(enigmaFile):
						rename(enigmaFile, f"{enigmaFile}x")
				except OSError as err:
					print(f"[MultiBoot] hideSlot Error {err.errno}: Unable to hide item '{enigmaFile}' in slot '{self.slotCode}' ({self.device})!  ({err.strerror})")
			self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self.cleanUpSlot)

	def wipeSlotMounted(self, data, retVal, extraArgs):  # Part of wipeSlot().
		if retVal:
			print(f"[MultiBoot] wipeSlotMounted Error {retVal}: Unable to mount slot '{self.slotCode}' ({self.device})!")
			try:
				rmdir(self.tempDir)
			except OSError:
				pass
			self.callback(2)
			return
		rootDir = self.bootSlots[self.slotCode].get("rootsubdir")
		imageDir = realpath(join(self.tempDir, rootDir)) if rootDir else realpath(self.tempDir)
		mountDir = realpath(self.tempDir)
		if imageDir != mountDir and not imageDir.startswith(f"{mountDir}/"):
			print(f"[MultiBoot] wipeSlotMounted Error: Refusing to wipe unsafe slot path '{imageDir}'!")
			self.wipeSlotResult = 4
			self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self.wipeSlotUnmounted)
			return
		try:
			items = [join(imageDir, item) for item in listdir(imageDir)]
		except OSError as err:
			print(f"[MultiBoot] wipeSlotMounted Error {err.errno}: Unable to list slot '{self.slotCode}' ({imageDir})!  ({err.strerror})")
			self.wipeSlotResult = 4
			self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self.wipeSlotUnmounted)
			return
		self.wipeSlotResult = 0
		if items:
			self.console.ePopen([REMOVE, REMOVE, "-rf"] + items, self.wipeSlotRemoved)
		else:
			self.wipeSlotRemoved("", 0, None)

	def wipeSlotRemoved(self, data, retVal, extraArgs):  # Part of wipeSlot().
		if retVal:
			print(f"[MultiBoot] wipeSlotRemoved Error {retVal}: Unable to wipe all files in slot '{self.slotCode}' ({self.device})!")
			self.wipeSlotResult = 4
		self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self.wipeSlotUnmounted)

	def wipeSlotUnmounted(self, data, retVal, extraArgs):  # Part of wipeSlot().
		if retVal:
			print(f"[MultiBoot] wipeSlotUnmounted Error {retVal}: Unable to unmount slot '{self.slotCode}' ({self.device})!")
			self.callback(3)
			return
		rmdir(self.tempDir)
		if exists(DREAM_BOOT_FILE):
			self.updateDreamBootSection(self.slotCode)
		self.callback(self.wipeSlotResult)

	def revealSlot(self, data, retVal, extraArgs):  # Part of restoreSlot().
		if retVal:
			print(f"[MultiBoot] revealSlot Error {retVal}: Unable to mount slot '{self.slotCode}' ({self.device})!")
			self.callback(2)
		else:
			rootDir = self.bootSlots[self.slotCode].get("rootsubdir")
			imageDir = join(self.tempDir, rootDir) if rootDir else self.tempDir
			enigmaFile = ""  # This is in case the first join fails.
			try:
				enigmaFile = join(imageDir, "usr/bin/enigma2")
				hiddenFile = f"{enigmaFile}x.bin"
				if isfile(hiddenFile):
					rename(hiddenFile, enigmaFile)
				enigmaFile = join(imageDir, "usr/lib/enigma.info")
				hiddenFile = f"{enigmaFile}x"
				if isfile(hiddenFile):
					rename(hiddenFile, enigmaFile)
				enigmaFile = join(imageDir, "etc")
				hiddenFile = f"{enigmaFile}x"
				if isdir(hiddenFile):
					rename(hiddenFile, enigmaFile)
			except OSError as err:
				print(f"[MultiBoot] revealSlot Error {err.errno}: Unable to reveal item '{enigmaFile}' in slot '{self.slotCode}' ({self.device})!  ({err.strerror})")
			self.console.ePopen([UMOUNT, UMOUNT, self.tempDir], self.cleanUpSlot)

	def cleanUpSlot(self, data, retVal, extraArgs):  # Part of emptySlot() and restoreSlot().
		if retVal:
			print(f"[MultiBoot] emptySlotCleanUp Error {retVal}: Unable to unmount slot '{self.slotCode}' ({self.device})!")
			self.callback(3)
		else:
			rmdir(self.tempDir)
			if exists(DREAM_BOOT_FILE):
				self.updateDreamBootSection(self.slotCode)
			self.callback(0)

	def isFat32(self, device):
		try:
			with open(device, "rb") as fd:
				bootSector = fd.read(512)
				fsType = bootSector[82:90].decode("ascii", errors="ignore").strip()
				if fsType == "FAT32":
					return True
				else:
					return int.from_bytes(bootSector[36:40], "little") != 0
		except Exception:
			return False

	def resolveDevice(self, path):
		if islink(path):
			return realpath(path)
		else:
			return path

	def wipeChkroot(self, callback):
		self.callback = callback
		symlinkPath = "/dev/block/by-name/others"
		if exists(symlinkPath):
			realDevice = realpath(symlinkPath)
			if realDevice == "/dev/mmcblk0boot1":
				try:
					with open("/sys/block/mmcblk0boot1/force_ro", "w") as fn:
						fn.write("0")
				except Exception:
					self.callback(2)
					return
			if exists(realDevice) and exists(f"/sys/block/{basename(realDevice)}"):
				self.console.ePopen(["dd", "dd", "if=/dev/zero", f"of={realDevice}", "bs=512"], self.wipeChkrootComplete)
		else:
			self.callback(2)

	def wipeChkrootComplete(self, result, retval, extra_args=None):
		self.callback(retval)


MultiBoot = MultiBootClass()
