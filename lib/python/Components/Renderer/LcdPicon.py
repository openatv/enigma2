from os import listdir
from os.path import exists, getsize, isdir, join
from re import sub

from enigma import ePicLoad, ePixmap

from ServiceReference import ServiceReference
from Components.config import config
from Components.Harddisk import harddiskmanager
from Components.SystemInfo import BoxInfo
from Components.Renderer.Renderer import Renderer
from Tools.Alternatives import GetWithAlternative
from Tools.Directories import SCOPE_GUISKIN, SCOPE_SKINS, resolveFilename, sanitizeFilename

searchPaths = []
lastLcdPiconPath = None
BW = BoxInfo.getItem("displaytype") in ("bwlcd255", "bwlcd140") and not BoxInfo.getItem("grautec")


def resetLcdPiconPath():
	global lastLcdPiconPath
	lastLcdPiconPath = None


def getPiconPath():
	try:
		if not config.picon.mode.value:
			return None
		path = getattr(config.picon, f"set{config.picon.display.value}").path.value
	except AttributeError:
		return None
	return path if isdir(path) else None


def initLcdPiconPaths():
	global searchPaths
	searchPaths = []
	for mp in ("/usr/share/enigma2/", "/"):
		onMountpointAdded(mp)
	for part in harddiskmanager.getMountedPartitions():
		mp = join(part.mountpoint, "usr/share/enigma2")
		onMountpointAdded(part.mountpoint)
		onMountpointAdded(mp)


def onMountpointAdded(mountpoint):
	global searchPaths
	try:
		if BW or isdir(mountpoint + "piconlcd"):
			path = join(mountpoint, "piconlcd", "")
			if isdir(path) and path not in searchPaths:
				for fn in listdir(path):
					if fn.endswith(".png"):
						print(f"[LcdPicon] adding path: {path}")
						searchPaths.append(path)
						return
		path = join(mountpoint, "picon", "")
		if isdir(path) and path not in searchPaths:
			for fn in listdir(path):
				if fn.endswith(".png"):
					print(f"[LcdPicon] adding path: {path}")
					searchPaths.append(path)
					break
	except Exception as err:
		print(f"[LcdPicon] Failed to investigate {mountpoint}:{str(err)}")


def onMountpointRemoved(mountpoint):
	global searchPaths
	try:
		for path in [join(mountpoint, directory, "") for directory in ("piconlcd", "picon")]:
			if path in searchPaths:
				searchPaths.remove(path)
				print(f"[LcdPicon] removed path: {path}")
	except Exception:
		pass


def onPartitionChange(why, part):
	match why:
		case "add":
			onMountpointAdded(part.mountpoint)
		case "remove":
			onMountpointRemoved(part.mountpoint)


def findLcdPicon(serviceName):
	global lastLcdPiconPath
	if lastLcdPiconPath is not None:
		pngname = join(lastLcdPiconPath, f"{serviceName}.png")
		return pngname if exists(pngname) else ""
	else:
		path = getPiconPath()
		if path:
			lastLcdPiconPath = path
			pngname = join(lastLcdPiconPath, f"{serviceName}.png")
			return pngname if exists(pngname) else ""
		for path in searchPaths:
			if isdir(path) and not path.startswith("/media/net"):
				pngname = join(path, f"{serviceName}.png")
				if exists(pngname):
					lastLcdPiconPath = path
					return pngname
		return ""


def getLcdPiconName(serviceName):
	fields = GetWithAlternative(serviceName).split(":", 10)[:10]  # Remove the path and name fields, and replace ":" by "_"
	if not fields or len(fields) < 10:
		return ""
	pngname = findLcdPicon("_".join(fields))
	if not pngname and not fields[6].endswith("0000"):
		fields[6] = fields[6][:-4] + "0000"  # Remove "sub-network" from namespace
		pngname = findLcdPicon("_".join(fields))
	if not pngname and fields[0] != "1":
		fields[0] = "1"  # Fallback to 1 for other reftypes
		pngname = findLcdPicon("_".join(fields))
	if not pngname and fields[2] != "1":
		fields[2] = "1"  # Fallback to 1 for services with different service types
		pngname = findLcdPicon("_".join(fields))
	if not pngname:
		if (sName := ServiceReference(serviceName).getServiceName().replace('\x80', '').replace('\x86', '').replace('\x87', '')) and "SID 0x" not in sName and (utf8Name := sanitizeFilename(sName).lower()) and utf8Name != "__":  # avoid lookups on zero length service names
			legacyName = sub("[^a-z0-9]", "", utf8Name.replace("&", "and").replace("+", "plus").replace("*", "star"))  # legacy ascii service name picons
			pngname = findLcdPicon(utf8Name) or legacyName and findLcdPicon(legacyName) or findLcdPicon(sub(r"(fhd|uhd|hd|sd|4k)$", "", utf8Name).strip()) or legacyName and findLcdPicon(sub(r"(fhd|uhd|hd|sd|4k)$", "", legacyName).strip())
	return pngname


class LcdPicon(Renderer):
	GUI_WIDGET = ePixmap

	def __init__(self):
		Renderer.__init__(self)
		self.PicLoad = ePicLoad()
		self.PicLoad.PictureData.get().append(self.updatePicon)
		self.piconsize = (0, 0)
		self.pngname = ""
		self.lastPath = None
		defaultName = "lcd_picon_default" if BW else "picon_default"
		pngname = findLcdPicon(defaultName)
		self.defaultpngname = None
		if not pngname:
			tmp = resolveFilename(SCOPE_GUISKIN, f"{defaultName}.png")
			if exists(tmp):
				pngname = tmp
			else:
				pngname = resolveFilename(SCOPE_SKINS, f"skin_default/{defaultName}.png")
		if getsize(pngname):
			self.defaultpngname = pngname

	def applySkin(self, desktop, parent):
		attribs = self.skinAttributes[:]
		for (attrib, value) in self.skinAttributes:
			match attrib:
				case "path":
					self.addPath(value)
					attribs.remove((attrib, value))
				case "size":
					self.piconsize = value
		self.skinAttributes = attribs
		return Renderer.applySkin(self, desktop, parent)

	def postWidgetCreate(self, instance):
		self.changed((self.CHANGED_DEFAULT,))

	def changed(self, what):
		if self.instance:
			pngname = ""
			match what[0]:
				case 1 | 3 if self.source.text:
					pngname = getLcdPiconName(self.source.text)
					if not exists(pngname):  # No picon for service found
						pngname = self.defaultpngname
					if self.pngname != pngname:
						if pngname:  # We need to used ePicLoad to support 32Bit Picons for all Display types
							# Note: 1 + 100 is for 16 Bit LCD to force RGB
							self.PicLoad.setPara((self.piconsize[0], self.piconsize[1], 0, 0, 1, 101, "#FF000000"))
							self.PicLoad.startDecode(pngname)
						else:
							self.instance.hide()
						self.pngname = pngname
				case 2:
					self.pngname = ""
					self.instance.hide()

	def addPath(self, value):
		if exists(value):
			global searchPaths
			value = join(value, "")
			if value not in searchPaths:
				searchPaths.append(value)

	def updatePicon(self, picInfo=None):
		ptr = self.PicLoad.getData()
		if ptr is not None:
			self.instance.setPixmap(ptr.__deref__())
			self.instance.show()


harddiskmanager.on_partition_list_change.append(onPartitionChange)
initLcdPiconPaths()
