# PYTHON IMPORTS
from datetime import datetime, timedelta, timezone
from ipaddress import ip_address
from json import loads
from os.path import exists
from pathlib import Path
from re import IGNORECASE, compile, sub
from socket import gaierror, getaddrinfo, gethostname
from ssl import _create_unverified_context as SkipCertificateVerification, create_default_context
from time import time
from urllib.parse import quote_plus, unquote_plus, urlencode
from urllib.request import HTTPDigestAuthHandler, HTTPHandler, HTTPPasswordMgrWithDefaultRealm, HTTPSHandler, Request, build_opener
from xml.etree.ElementTree import ParseError, XML
from twisted.internet.reactor import callFromThread, callInThread

from enigma import eLabel, eSize, eTimer

from skin import parameters
from Components.About import GetIPsFromNetworkInterfaces
from Components.ActionMap import HelpableActionMap
from Components.config import config
from Components.ScrollLabel import ScrollLabel
from Components.SystemInfo import BoxInfo
from Components.Sources.List import List
from Components.Sources.StaticText import StaticText
from Screens.MessageBox import MessageBox
from Screens.Screen import Screen
from Screens.Setup import Setup
from Screens.VirtualKeyBoard import VirtualKeyBoard
from Tools.BoundFunction import boundFunction
from Tools.Hex2strColor import Hex2strColor
from Tools.ServiceAction import ServiceAction

# GLOBALS
MODULE_NAME = __name__.split(".")[-1]
LOG_OK = compile(r": (found|cache)|cardok", IGNORECASE)
LOG_ERROR = compile(r"timeout|not found|rejected|error|fail|invalid|needinit", IGNORECASE)
LOG_WARNING = compile(r"restart|disabled|warning|expired", IGNORECASE)
STATUS_ERROR = compile(r"error|needinit|unknown|no card|disconnected|^off$", IGNORECASE)
HTML_TAG = compile(r"<[^>]*>")
CONTROL_CHARACTERS = compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f]")
CLIENT_ORDER = {"s": 0, "h": 1, "p": 2, "r": 3, "c": 4, "a": 5}  # Every other type follows.


def isLoopback(host):
	if host == "localhost":
		return True
	try:
		return ip_address(host).is_loopback
	except ValueError:
		return False


def isLocalHost(host):
	if isLoopback(host):
		return True
	if host.lower() == gethostname().lower():
		return True
	try:
		targetIPs = {info[4][0] for info in getaddrinfo(host, None)}
	except gaierror:
		return False
	localIPs = {"127.0.0.1", "::1"}
	try:
		localIPs |= {ip for _, ip in GetIPsFromNetworkInterfaces()}
	except OSError:
		pass
	return bool(targetIPs & localIPs)


def camDisplayName(text):
	return "NCam" if "ncam" in (text or "").lower() else "OSCam"


class OSCamGlobals():
	def __init__(self):
		pass

	def openWebIF(self, part="status", label="", fmt="json", log=False, params=None):
		udata = self.getUserData()
		if isinstance(udata, str):
			return False, None, None, None, udata.encode()
		proto, ip, port, user, pwd, api, signstatus = udata
		webifok, url, result = self.callApi(proto=proto, ip=ip, port=port,
						username=user, password=pwd, api=api,
						fmt=fmt, part=part, label=label, log=log, params=params)
		return webifok, api, url, signstatus, result

	def parseWebIFJSON(self, result, tag="oscam"):
		if not result:
			return None
		try:
			response = loads(result)
		except (ValueError, RecursionError):
			return None
		data = response.get(tag) if isinstance(response, dict) else None
		if not isinstance(data, dict):
			return None
		status = data.get("status", {})
		if not isinstance(status, dict) or not isinstance(data.get("sysinfo", {}), dict):
			return None
		for entries in (status.get("client", []), data.get("entitlements", [])):
			if not isinstance(entries, list) or not all(isinstance(x, dict) for x in entries):
				return None
		return data

	def confPath(self):
		cam, api = "ncam", "api"
		webif = ipv6compiled = False
		port = signstatus = data = error = conffile = url = verfile = None
		cam = cam if cam in BoxInfo.getItem("CurrentSoftcam").split("/")[-1].lower() else "oscam"
		verfilename = f"{cam}.version"
		api = f"{cam}{api}"
		if config.oscaminfo.userDataFromConf.value:  # Find and parse running oscam, ncam (auto)
			verfile = f"/tmp/.{verfilename.split('.')[0]}/{verfilename}"
			if exists(verfile):
				data = Path(verfile).read_text()
		else:  # Find and parse running oscam, ncam (api)
			webifok, url, result = self.callApi(proto="https" if config.oscaminfo.usessl.value else "http",
												ip=str(config.oscaminfo.ip.value),
												port=str(config.oscaminfo.port.value),
												username=str(config.oscaminfo.username.value),
												password=str(config.oscaminfo.password.value),
												api=api, fmt="html", part="files", label=verfilename)
			result = result.decode("UTF-8", "ignore")
			if webifok:
				try:
					xml = XML(result).find("file")
					data = xml.text.strip() if xml is not None else None
				except ParseError:
					pass
			else:
				error = result

		if data:
			self.confPath.__func__._content = data
			for i in self.confPath.__func__._content.splitlines():
				if "web interface support:" in i.lower():
					webif = {"no": False, "yes": True}.get(i.split(":")[1].strip(), False)
				elif "webifport:" in i.lower():
					port = i.split(":")[1].strip()
					if port == "0":
						port = None
				elif "configdir:" in i.lower():
					conffile = f"{i.split(':')[1].strip()}{verfilename.replace('version', 'conf')}"
				elif "ipv6 support:" in i.lower():
					ipv6compiled = {"no": False, "yes": True}.get(i.split(":")[1].strip())
				elif "signature:" in i.lower():
					signstatus = i.split(":")[1].strip()
				elif "subject:" in i.lower():
					signstatus = f"{i.split(':')[1].strip()} ({signstatus})"
				else:
					continue
		else:
			error = f"unexpected result from {(verfile or '')}{(url or '')}" if not error else error
		return webif, port, api, ipv6compiled, signstatus, conffile, error

	def getUserData(self):
		ret = _("No system softcam configured!")
		if BoxInfo.getItem("ShowOscamInfo"):
			webif, port, api, ipv6compiled, signstatus, conffile, error = self.confPath()  # (True, 'http', '127.0.0.1', '8080', '/etc/tuxbox/config/oscam-trunk/', True, 'CN=...', 'oscam.conf', None)
			ip, proto, blocked = "127.0.0.1", "http", False  # Assume that oscam webif is NOT blocking localhost, IPv6 is also configured if it is compiled in, and no user and password are required
			user = pwd = None
			conffile = f"{conffile or 'oscam.conf'}"
			ret = _("%s webif disabled") % camDisplayName(api) if not error else error
			if webif and port is not None:  # oscam reports it got webif support and webif is running (Port != 0)
				if config.oscaminfo.userDataFromConf.value:  # Find and parse running oscam, ncam (auto)
					if conffile is not None and exists(conffile):  # If we have a config file, we need to investigate it further
						with open(conffile) as data:
							for i in data:
								if "httpuser" in i.lower():
									user = i.split("=")[1].strip()
								elif "httppwd" in i.lower():
									pwd = i.split("=")[1].strip()
								elif "httpport" in i.lower():
									port = i.split("=")[1].strip()
									if port.startswith('+'):
										proto = "https"
										port = port.replace("+", "")
								elif "httpallowed" in i.lower():
									blocked = True  # Once we encounter a httpallowed statement, we have to assume oscam webif is blocking us ...
									allowed = i.split("=")[1].strip()
									if "::1" in allowed or "127.0.0.1" in allowed or "0.0.0.0-255.255.255.255" in allowed:
										blocked = False  # ... until we find either 127.0.0.1 or ::1 in allowed list
										ip = "::1" if ipv6compiled else "127.0.0.1"
									if "::1" not in allowed:
										ip = "127.0.0.1"
				else:  #Use custom defined parameters
					proto = "https" if config.oscaminfo.usessl.value else "http"
					ip = str(config.oscaminfo.ip.value)
					port = str(config.oscaminfo.port.value)
					user = str(config.oscaminfo.username.value)
					pwd = str(config.oscaminfo.password.value)
				if not blocked:
					ret = proto, ip, port, user, pwd, api, signstatus
		return ret

	def callApi(self, proto="http", ip="127.0.0.1", port="83", username=None, password=None, api="oscamapi", fmt="json", part="status", label="", log=False, params=None):
		webhandler = HTTPHandler if proto == "http" else HTTPSHandler(context=(create_default_context() if config.oscaminfo.verifycert.value else SkipCertificateVerification()))  # NOSONAR silence S4830 + S5527
		if part in ["readerlist", "userstats"]:
			appendix = f"&{urlencode(params)}" if params else ""
			url = f"{proto}://{ip}:{port}/{api}.{fmt}?part={part}{appendix}"
		elif part == "status":
			style, appendix = ("html", "&appendlog=1") if log else (fmt, "")
			if params:
				appendix = f"{appendix}&{urlencode(params)}"
			url = f"{proto}://{ip}:{port}/{api}.{style}?part=status{appendix}"
		elif part in ["restart", "shutdown"]:
			url = f"{proto}://{ip}:{port}/shutdown.html?action={part}"
		elif label:
			key = "file" if part == "files" else "label"                                            # e.g. http://127.0.0.1:8080/oscamapi.html?part=files&file=oscam.conf
			url = f"{proto}://{ip}:{port}/{api}.{fmt}?part={part}&{key}={quote_plus(label)}"        # e.g. http://127.0.0.1:8080/oscamapi.json?part=entitlement&label=MyReader
		opener = build_opener(webhandler)
		if username and password and url:
			pwman = HTTPPasswordMgrWithDefaultRealm()
			pwman.add_password(None, url, username, password)
			authhandler = HTTPDigestAuthHandler(pwman)
			opener = build_opener(webhandler, authhandler)
		try:
			#print("[%s] DEBUG in module 'callApi': API call: %s" % (MODULE_NAME, url))
			# Add cache-busting parameter and no-cache headers to prevent stale data
			cache_buster = f"&_t={int(time() * 1000)}" if "?" in url else f"?_t={int(time() * 1000)}"
			request = Request(url + cache_buster)
			request.add_header("Cache-Control", "no-cache, no-store, must-revalidate")
			request.add_header("Pragma", "no-cache")
			request.add_header("Expires", "0")
			data = opener.open(request, timeout=5).read()
			return True, url, data
		except (OSError, UnicodeError) as error:
			if hasattr(error, "reason"):
				errmsg = str(error.reason)
			elif hasattr(error, "errno"):
				errmsg = str(error.errno)
			else:
				errmsg = str(error)
			print(f"[{MODULE_NAME}] ERROR in module 'callApi': Unexpected error accessing WebIF: {errmsg}")
			return False, url, errmsg.encode("UTF-8", "ignore")

	def parseTimestamp(self, value):
		if not value:
			return None
		try:
			return datetime.fromisoformat(value)
		except ValueError:
			try:
				return datetime.strptime(value, "%d.%m.%YT%H:%M:%S%z")
			except ValueError:
				return None

	def getCapabilities(self):
		if hasattr(self.confPath.__func__, "_content") and self.confPath.__func__._content:
			content = self.confPath.__func__._content
			idx = content.lower().find("web interface support")
			if idx != -1:
				section = content[idx:]
				return True, section
		return False, "<no capabilities found>"

	def updateLog(self):
		webifok, api, url, signstatus, result = self.openWebIF(log=True)
		ret, result = False, result.decode("UTF-8", "ignore")
		if webifok:
			try:
				xml = XML(result).find("log")
				ret, result = True, xml.text.strip() if xml is not None and xml.text else "<no log found>"
			except ParseError:
				pass
		return ret, result

	def hideText(self, text):
		return "\u2022" * len(text) if text and config.softcam.hideServerName.value else text

	def readConfigFile(self, name):
		"""Read a file of the softcam, return success and its text or the error message"""
		webifok, api, url, signstatus, result = self.openWebIF(part="files", label=name, fmt="html")
		text = CONTROL_CHARACTERS.sub("", result.decode("UTF-8", "replace"))
		if webifok:
			try:
				xml = XML(text).find("file")
				if xml is not None:
					return True, (xml.text or "").strip()
			except ParseError:
				pass
			text = _("Invalid response from WebIF.")
		return False, text

	def hideLogNames(self, line):  # The same data that the client list hides: the IP addresses and the reader that answered.
		if config.softcam.hideServerName.value:
			line = sub(r"\b\d{1,3}(?:\.\d{1,3}){3}\b", lambda match: self.hideText(match.group()), line)
			line = sub(r"(\) by )(\S+)", lambda match: f"{match.group(1)}{self.hideText(match.group(2))}", line)
		return line

	def colorizeLog(self, lines, widget):  # The colors follow the text color of the skin, so they are readable on light and on dark backgrounds.
		textColor = widget.getForegroundColor() & 0xFFFFFF
		luminance = ((textColor >> 16) * 299 + (textColor >> 8 & 0xFF) * 587 + (textColor & 0xFF) * 114) // 1000
		defaultColors = (0x00006400, 0x00A00000, 0x00804000) if luminance < 128 else (0x0060E060, 0x00FF8080, 0x00FFD060)
		okColor, errorColor, warningColor = parameters.get("OSCamInfoLogColors", defaultColors)
		result = []
		for line in lines:
			if LOG_OK.search(line):
				color = okColor
			elif LOG_ERROR.search(line):
				color = errorColor
			elif LOG_WARNING.search(line):
				color = warningColor
			else:
				color = textColor
			result.append(f"{Hex2strColor(color)}{self.hideLogNames(line)}")
		return "\n".join(result)


class OSCamInfo(Screen, OSCamGlobals):
	skin = """
		<screen name="OSCamInfo" position="center,center" size="1950,1080" backgroundColor="#10101010" title="OSCam Information" flags="wfNoBorder" resolution="1920,1080">
			<ePixmap pixmap="icons/OscamLogo.png" position="15,15" size="80,80" scale="1" alphatest="blend" />
			<widget source="Title" render="Label" position="15,15" size="1905,60" font="Regular;40" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<widget source="global.CurrentTime" render="Label" position="1710,15" size="210,90" font="Regular;75" noWrap="1" halign="center" valign="bottom" foregroundColor="#00FFFFFF" backgroundColor="#1A0F0F0F" transparent="1">
				<convert type="ClockToText">Default</convert>
			</widget>
			<widget source="global.CurrentTime" render="Label" position="1470,15" size="240,40" font="Regular;24" noWrap="1" halign="right" valign="bottom" foregroundColor="#00FFFFFF" backgroundColor="#1A0F0F0F" transparent="1">
				<convert type="ClockToText">Format:%A</convert>
			</widget>
			<widget source="global.CurrentTime" render="Label" position="1470,51" size="240,40" font="Regular;24" noWrap="1" halign="right" valign="bottom" foregroundColor="#00FFFFFF" backgroundColor="#1A0F0F0F" transparent="1">
				<convert type="ClockToText">Format:%e. %B</convert>
			</widget>
			<widget source="buildinfos" render="Label" position="360,64" size="1200,40" font="Regular;30" halign="center" valign="center" foregroundColor="#092CBDF" backgroundColor="#10101010"/>
			<widget source="extrainfos" render="Label" position="15,102" size="1905,32" font="Regular;26" halign="center" valign="center" foregroundColor="#092CBDF" backgroundColor="#10101010"/>
			<widget source="timerinfos" render="Label" position="15,136" size="1905,34" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010"/>
			<!-- Server / Reader / Clients -->
			<eLabel text="#" position="15,172" size="23,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Reader/User" position="40,172" size="173,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="AU" position="215,172" size="88,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Address" position="305,172" size="168,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Port" position="475,172" size="88,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Protocol" position="565,172" size="223,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="srvid:caid@provid" position="790,172" size="268,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Last Channel" position="1060,172" size="233,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="LB Value/Reader" position="1295,172" size="233,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Online\nIdle" position="1530,172" size="163,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Status" position="1695,172" size="210,36" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="outlist" render="Listbox" position="15,210" size="1890,600" backgroundColor="#10b3b3b3" enableWrapAround="1" scrollbarMode="showOnDemand" >
				<convert type="TemplatedMultiContent">
					{"template": [  # index 0 is backgroundcolor
					MultiContentEntryText(pos=(0,0), size=(23,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=1),  # type
					MultiContentEntryText(pos=(25,0), size=(173,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=2),  # Reader/User
					MultiContentEntryText(pos=(200,0), size=(88,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=3),  # AU
					MultiContentEntryText(pos=(290,0), size=(168,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=4),  # Adress
					MultiContentEntryText(pos=(460,0), size=(88,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=5),  # Port
					MultiContentEntryText(pos=(550,0), size=(223,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER|RT_WRAP, color=0x000000, backcolor=MultiContentTemplateColor(0), text=6),  # Protocol
					MultiContentEntryText(pos=(775,0), size=(268,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=7),  # srvid:caid@provid
					MultiContentEntryText(pos=(1045,0), size=(233,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER|RT_WRAP, color=0x000000, backcolor=MultiContentTemplateColor(0), text=8),  # Last Channel
					MultiContentEntryText(pos=(1280,0), size=(233,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=9),  # LB Value/Reader
					MultiContentEntryText(pos=(1515,0), size=(163,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER|RT_WRAP, color=0x000000, backcolor=MultiContentTemplateColor(0), text=10),  # Online+Idle
					MultiContentEntryText(pos=(1680,0), size=(210,75), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=11)  # Status
					], "fonts": [gFont("Regular",27)], "itemHeight":75
					}
				</convert>
			</widget>
			<widget name="logtext" position="15,812" size="1890,150" font="Regular;24" halign="left" valign="top" padding="10,0,10,0" foregroundColor="black" backgroundColor="#10ECEAF6" noWrap="0" scrollbarMode="showNever" />
			<eLabel text="System Ram" position="15,964" size="171,42" font="Regular;27" halign="center" valign="center" foregroundColor="#FFFF30" backgroundColor="#105a5a5a" />
			<widget source="total" render="Label" position="188,964" size="228,42" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="used" render="Label" position="418,964" size="228,42" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="free" render="Label" position="648,964" size="228,42" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="buffer" render="Label" position="878,964" size="228,42" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="camname" render="Label" position="1108,964" size="125,42" font="Regular;27" valign="center" halign="center" foregroundColor="#FFFF30" backgroundColor="#105a5a5a" />
			<widget source="virtuell" render="Label" position="1235,964" size="338,42" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="resident" render="Label" position="1575,964" size="330,42" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel name="red" position="20,1010" size="10,65" backgroundColor="red" zPosition="1" />
			<eLabel name="green" position="320,1010" size="10,65" backgroundColor="green" zPosition="1" />
			<eLabel name="yellow" position="620,1010" size="10,65" backgroundColor="yellow" zPosition="1" />
			<eLabel name="blue" position="920,1010" size="10,65" backgroundColor="blue" zPosition="1" />
			<widget source="key_red" render="Label" position="40,1020" size="380,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_green" render="Label" position="340,1020" size="380,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_yellow" render="Label" position="640,1020" size="380,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_blue" render="Label" position="940,1020" size="380,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_OK" render="Label" position="1185,1020" size="60,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey">
				<convert type="ConditionalShowHide" />
			</widget>
			<widget source="key_entitlements" render="Label" position="1260,1020" size="250,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey">
				<convert type="ConditionalShowHide" />
			</widget>
			<widget source="key_menu" render="Label" position="1515,1020" size="120,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
			<widget source="key_info" render="Label" position="1650,1020" size="120,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
			<widget source="key_exit" render="Label" position="1785,1020" size="120,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
		</screen>
		"""

	def __init__(self, session):
		Screen.__init__(self, session)
		self.skinName = "OSCamInfo"
		self.setTitle(_("OSCamInfo: Information"))
		self.rulist = []
		self.lastWebifOk = False
		self.isLocal = False
		self._isLocalKey = None
		self._fetchInProgress = False
		self.actionsClosed = False
		self.camName = camDisplayName(BoxInfo.getItem("CurrentSoftcam"))
		self["buildinfos"] = StaticText()
		self["extrainfos"] = StaticText()
		self["timerinfos"] = StaticText()
		self["outlist"] = List([])
		self["logtext"] = ScrollLabel(_("<no log found>"))
		self["total"] = StaticText()
		self["used"] = StaticText()
		self["free"] = StaticText()
		self["buffer"] = StaticText()
		self["camname"] = StaticText()
		self["virtuell"] = StaticText()
		self["resident"] = StaticText()
		self["key_red"] = StaticText(_("Shutdown %s") % self.camName)
		self["key_green"] = StaticText(_("Restart %s") % self.camName)
		self["key_yellow"] = StaticText(_("Show Capabilities"))
		self["key_blue"] = StaticText(_("Show Log"))
		self["key_OK"] = StaticText()
		self["key_entitlements"] = StaticText()
		self["key_menu"] = StaticText(_("Menu"))
		self["key_info"] = StaticText(_("Info"))
		self["key_exit"] = StaticText(_("Exit"))
		self["actions"] = HelpableActionMap(self, ["NavigationActions", "OkCancelActions", "ColorActions", "MenuActions", "InfoActions"], {
			"ok": (self.keyOk, _("Show entitlements")),
			"info": (self.keyDetails, _("Show details")),
			"cancel": (self.exit, _("Close the screen")),
			"menu": (self.keyMenu, _("Open Settings")),
			"red": (self.keyShutdown, _("Shutdown %s") % self.camName),
			"green": (self.keyRestart, _("Restart %s") % self.camName),
			"yellow": (self.keyInfo, _("Open Capability")),
			"blue": (self.keyBlue, _("Open Log"))
			}, prio=1, description=_("OSCamInfo Actions"))
		self.updateKeyLabels()
		self.loop = eTimer()
		self.loop.callback.append(self._triggerDataUpdate)
		self.actionRefreshTimer = eTimer()
		self.actionRefreshTimer.callback.append(self._triggerDataUpdate)
		self.onClose.append(self.closeActions)
		self.onLayoutFinish.append(self.onLayoutFinished)
		self.bgColors = parameters.get("OSCamInfoBGcolors", (0x10fcfce1, 0x10f1f6e6, 0x10e2e0ef))
		self.errorColor = parameters.get("OSCamInfoErrorColor", None if "OSCamInfoBGcolors" in parameters else 0x10f6c9c9)  # Do not mix the default color with the colors of a skin.

	def onLayoutFinished(self):
		self.showHideKeyOk()
		self["outlist"].onSelectionChanged.append(self.showHideKeyOk)
		# Check config in background to avoid blocking
		if config.oscaminfo.userDataFromConf.value:
			callInThread(self._checkConfPath)
		else:
			self._triggerDataUpdate()
			if config.oscaminfo.autoUpdate.value:
				self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def _checkConfPath(self):
		"""Check confPath in background thread"""
		callFromThread(self._onConfPathChecked, self.confPath()[0])

	def _onConfPathChecked(self, confPathResult):
		"""Handle confPath result"""
		if getattr(self, "actionsClosed", True):
			return
		if confPathResult is None:
			config.oscaminfo.userDataFromConf.value = False
			config.oscaminfo.userDataFromConf.save()
		self._triggerDataUpdate()
		if config.oscaminfo.autoUpdate.value:
			self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def _triggerDataUpdate(self):
		"""Trigger data fetch in background thread"""
		callInThread(self._fetchOScamData)

	def _updateIsLocal(self):
		key = (bool(config.oscaminfo.userDataFromConf.value), str(config.oscaminfo.ip.value))
		if key != self._isLocalKey:
			self._isLocalKey = key
			self.isLocal = key[0] or isLocalHost(key[1])

	def _fetchOScamData(self):
		"""Fetch data in background thread, then update UI"""
		if getattr(self, "_fetchInProgress", True):  # The screen may be closed before the thread starts.
			return
		self._fetchInProgress = True
		try:
			self._updateIsLocal()
			callFromThread(self._mainDataReceived, *self.openWebIF())
		finally:
			self._fetchInProgress = False

	def _mainDataReceived(self, webifok, api, url, signstatus, result):
		if getattr(self, "actionsClosed", True):  # Screen.doClose clears instance attributes before a pending request may finish.
			return
		self.lastWebifOk = webifok
		self._updateMainUI(webifok, api, url, signstatus, result)
		self.updateKeyLabels()

	def updateKeyLabels(self):
		self["key_red"].setText(_("Shutdown %s") % self.camName if self.lastWebifOk else "")
		if self.lastWebifOk:
			self["key_green"].setText(_("Restart %s") % self.camName)
		elif self.isLocal:
			self["key_green"].setText(_("Start %s") % self.camName)
		else:
			self["key_green"].setText("")
		self["actions"].setEnabledAction("red", self.lastWebifOk)
		self["actions"].setEnabledAction("green", self.lastWebifOk or self.isLocal)

	def _updateMainUI(self, webifok, api, url, signstatus, result):
		"""Update main UI"""
		ctime = datetime.fromisoformat(datetime.now(timezone.utc).astimezone().isoformat())
		currtime = "Protocol Time: %s - %s" % (ctime.strftime("%x"), ctime.strftime("%X"))
		na = _("n/a")
		tag, camname = {"oscamapi": ("oscam", "OSCam"), "ncamapi": ("ncam", "NCam"), None: (na, na)}.get(api)
		if camname != na:
			self.camName = camname
		if webifok:
			jsonData = self.parseWebIFJSON(result, tag)
			if jsonData is None:
				self["extrainfos"].setText(_("Invalid JSON response from WebIF. Status information may be out of date."))
				return
			sysinfo = jsonData.get("sysinfo", {})
			# GENERAL INFOS (timing, memory usage)
			stime_iso = jsonData.get("starttime", None)
			stime_dt = self.parseTimestamp(stime_iso)
			starttime = "Start Time: %s - %s" % (stime_dt.strftime("%x"), stime_dt.strftime("%X")) if stime_dt else (na, na)
			runtime = "%s Run Time: %s" % (camname, jsonData.get("runtime", na))
			version = "%s: %s" % (camname, jsonData.get("version", na))
			srvidfile = "srvidfile: %s" % jsonData.get("srvidfile", na)
			url = "%s: %s//%s" % (_("Host"), url.split('/')[0], url.split('/')[2])
			signed = "%s: %s" % (_("Signed by"), signstatus) if signstatus else ""
			rulist = []
			# MAIN INFOS {'s': 'server', 'h': 'http', 'p': 'proxy', 'r': 'reader', 'c': 'cccam_ext', 'x': 'cache exchange', 'm': 'monitor'}
			outlist = []
			for client in jsonData.get("status", {}).get("client", []):
				connection = client.get("connection", {})
				request = client.get("request", {})
				times = client.get("times", {})
				currtype = client.get("type", "")
				readeruser = unquote_plus({"s": "root", "h": "root", "p": client.get("rname_enc", ""), "r": client.get("rname_enc", ""), "c": client.get("name_enc", "")}.get(currtype, na))
				au = {"-1": "ON", "0": "OFF", "1": "ACTIVE"}.get(client.get("au", na), na)
				ip = self.hideText(connection.get("ip", ""))
				port = connection.get("port", na)
				protocol = "\n".join(client.get("protocol", "").split(" "))
				srinfo = "%s:%s@%s" % (request.get("srvid", na), request.get("caid", na), request.get("provid", na))
				chinfo = "%s\n%s" % (request.get("chname", na), request.get("chprovider", na))
				answered = self.hideText(request.get("answered", ""))
				ecmtime = request.get("ecmtime", na)
				lbvaluereader = "%s (%s ms)" % (answered, ecmtime) if answered and ecmtime else request.get("lbvalue", na)
				login_iso = times.get("login")
				login_dt = self.parseTimestamp(login_iso)
				loginfmt = login_dt.strftime("%X").replace(" days", "d").replace(" day", "d") if login_dt else na
				idle_iso = times.get("idle")
				loginfmt += "\n%s" % (self.strf_delta(timedelta(seconds=float(idle_iso))) if idle_iso else na)
				status = connection.get("status", na)
				totentitlements = connection.get("totentitlements", "0")
				totentitlements = int(totentitlements) if totentitlements.isdigit() else 0
				entitlements = connection.get("entitlements", [])
				locentitlements = 0
				for entitlement in entitlements:
					value = entitlement.get("locals", "0")
					value = int(value) if value.isdigit() else 0
					locentitlements = max(locentitlements, value)
				maxentitlements = locentitlements
				for entitlement in entitlements:
					for element in ["cccount", "ccchop1", "ccchop2", "ccchopx", "ccccurr", "cccres0", "cccres1", "cccresx", "cccreshare"]:
						value = entitlement.get(element, "0")
						value = int(value) if value.isdigit() else 0
						maxentitlements = max(maxentitlements, value)
				rulist.append((currtype, readeruser, totentitlements or maxentitlements, client))
				if currtype in ["p", "r"]:
					status += "\n(%s entitlements)" % totentitlements if totentitlements else "\n(%s of %s cards)" % (locentitlements, maxentitlements)
				bgcolor = self.bgColors[min({"p": 0, "r": 0, "c": 1}.get(currtype, 2), len(self.bgColors) - 1)]
				if self.errorColor is not None and currtype in ["p", "r"] and STATUS_ERROR.search(connection.get("status", "")):
					bgcolor = self.errorColor
				outlist.append((bgcolor, currtype, readeruser, au, ip, port, protocol, srinfo, chinfo, lbvaluereader, loginfmt, status))
			outlist.sort(key=lambda val: CLIENT_ORDER.get(val[1], 6))  # sort according column 'client type' by customized sort order
			rulist.sort(key=lambda val: CLIENT_ORDER.get(val[0], 6))  # sort according column 'client type' by customized sort order
			self.rulist = rulist
			self["buildinfos"].setText("%s | %s | %s" % (version, srvidfile, url))
			self["extrainfos"].setText("%s" % signed)
			self["timerinfos"].setText("%s | %s | %s" % (currtime, starttime, runtime))
			self["total"].setText("Total: %s" % sysinfo.get("mem_cur_total", na))
			self["used"].setText("Used: %s" % sysinfo.get("mem_cur_used", na))
			self["free"].setText("Free: %s" % sysinfo.get("mem_cur_free", na))
			self["buffer"].setText("Buffer: %s" % sysinfo.get("mem_cur_buff", na))
			self["camname"].setText("%s" % camname)
			self["virtuell"].setText("Virtuell memory: %s" % sysinfo.get("%s_vmsize" % tag, na))
			self["resident"].setText("Resident Set: %s" % sysinfo.get("%s_rsssize" % tag, na))
			self["outlist"].updateList(outlist)
			self.displayLog()
		else:
			self["buildinfos"].setText(url)
			errtext = result.decode("UTF-8", "ignore")
			if self.isLocal:
				self["extrainfos"].setText(_("%s is currently stopped or unreachable. Press GREEN to start it.") % self.camName)
			else:
				self["extrainfos"].setText(_("Unexpected error accessing WebIF: %s") % errtext)
			self["timerinfos"].setText(currtime)  # set at least one element just for having the attribute 'activeComponents'

	def strf_delta(self, td):  # converts deltatime-format in hours (e.g. '2 days, 01:00' in '49:00:00')
		h, r = divmod(int(td.total_seconds()), 60 * 60)
		m, s = divmod(r, 60)
		h, m, s = (str(x).zfill(2) for x in (h, m, s))
		return f"{h}:{m}:{s}"

	def displayLog(self):
		def fetchLog():
			callFromThread(self._updateLogUI, *self.updateLog())
		callInThread(fetchLog)

	def _updateLogUI(self, logok, result):
		if getattr(self, "actionsClosed", True):
			return
		if logok:
			self["logtext"].setText(self.colorizeLog(result.splitlines(), self["logtext"]))
			self["logtext"].moveBottom()
		else:
			self["extrainfos"].setText(_("Unexpected error accessing WebIF: %s") % result)

	def showHideKeyOk(self):
		idx = self["outlist"].getSelectedIndex()
		if self.rulist and self.rulist[idx][2] > 0 and self.rulist[idx][0] in ["p", "r"]:
			self["key_OK"].setText(_("OK"))
			self["key_entitlements"].setText(_("Entitlements"))
		else:
			self["key_OK"].setText("")
			self["key_entitlements"].setText("")

	def menuCallback(self):
		self._triggerDataUpdate()
		self.keyCallback()

	def keyCallback(self):
		if config.oscaminfo.autoUpdate.value:
			self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def keyOk(self):
		idx = self["outlist"].getSelectedIndex()
		if self.rulist and self.rulist[idx][2] > 0 and self.rulist[idx][0] in ["p", "r"]:
			self.loop.stop()
			self.session.openWithCallback(self.keyCallback, OSCamEntitlements, self.rulist[idx][1])

	def keyDetails(self):
		idx = self["outlist"].getSelectedIndex()
		if self.rulist and idx < len(self.rulist):
			self.loop.stop()
			self.session.openWithCallback(self.menuCallback, OSCamInfoDetails, self.rulist[idx][3], self.rulist[idx][1])

	def keyMenu(self):
		self.session.openWithCallback(self.menuCallback, OSCamInfoSetup)

	def keyShutdown(self):
		if self.isLocal:
			msg = _("Do you really want to stop %s?") % self.camName
		else:
			msg = _("Do you really want to shut down %s?\n\nATTENTION: To reactivate %s, a complete receiver restart must be carried out!") % (self.camName, self.camName)
		self.session.openWithCallback(boundFunction(self.msgboxCB, "shutdown"), MessageBox, msg, MessageBox.TYPE_YESNO, timeout=10, default=False)

	def keyRestart(self):
		if not self.lastWebifOk:
			self.session.openWithCallback(boundFunction(self.msgboxCB, "start"), MessageBox, _("%s is currently not running.\n\nDo you want to start it?") % self.camName, MessageBox.TYPE_YESNO, timeout=10, default=True)
		else:
			self.session.openWithCallback(boundFunction(self.msgboxCB, "restart"), MessageBox, _("Do you really want to restart %s?") % self.camName, MessageBox.TYPE_YESNO, timeout=10, default=False)

	def keyInfo(self):
		self.loop.stop()
		self.session.openWithCallback(self.keyCallback, OSCamInfoCapability)

	def keyBlue(self):
		self.loop.stop()
		self.session.openWithCallback(self.keyCallback, OSCamInfoLog)

	def _afterAction(self, action, exitCode=None):
		# Screen.doClose clears instance attributes before a pending action may finish.
		if getattr(self, "actionsClosed", True):
			return
		if exitCode:
			messages = {
				"start": _("Starting %s failed (exit code %s)"),
				"stop": _("Stopping %s failed (exit code %s)"),
				"restart": _("Restarting %s failed (exit code %s)"),
			}
			self._showActionError(messages.get(action, _("%s action failed (exit code %s)")) % (self.camName, exitCode))
		self.actionRefreshTimer.start(3000, True)
		self.updateKeyLabels()
		if config.oscaminfo.autoUpdate.value:
			self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def _localAction(self, action):
		sa = ServiceAction("softcam")
		{"start": sa.start, "stop": sa.stop, "restart": sa.restart}[action](boundFunction(self._afterAction, action))

	def _remoteAction(self, action):
		def doAction():
			webifok, api, url, signstatus, result = self.openWebIF(part=action)
			callFromThread(self.remoteActionFinished, action, webifok, result)
		callInThread(doAction)

	def remoteActionFinished(self, action, webifok, result):
		if getattr(self, "actionsClosed", True):
			return
		if not webifok:
			self._showActionError(result)
		self._afterAction(action)

	def closeActions(self):
		self.actionsClosed = True
		self.loop.stop()
		self.actionRefreshTimer.stop()

	def msgboxCB(self, action, answer):
		if answer:
			self.loop.stop()
			localAction = {"shutdown": "stop", "restart": "restart", "start": "start"}[action]
			if self.isLocal:
				self._localAction(localAction)
			else:
				self._remoteAction(action)

	def _showActionError(self, result):
		"""Show action error"""
		print("[%s] ERROR in module 'msgboxCB': %s" % (MODULE_NAME, "Unexpected error accessing WebIF: %s" % result))
		self.session.open(MessageBox, _("Unexpected error accessing WebIF: %s") % result, MessageBox.TYPE_ERROR, timeout=3, close_on_any_key=True)

	def exit(self):
		self.loop.stop()
		self.close()


class OSCamEntitlements(Screen, OSCamGlobals):
	skin = """
		<screen name="OSCamEntitlements" position="center,center" size="1920,1080" backgroundColor="#10101010" title="OSCam Entitlements" flags="wfNoBorder" resolution="1920,1080">
			<ePixmap pixmap="icons/OscamLogo.png" position="15,15" size="80,80" scale="1" alphatest="blend" />
			<widget source="Title" render="Label" position="15,15" size="1905,60" font="Regular;40" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<widget source="global.CurrentTime" render="Label" position="1710,15" size="210,90" font="Regular;75" noWrap="1" halign="center" valign="bottom" foregroundColor="#00FFFFFF" backgroundColor="#1A0F0F0F" transparent="1">
				<convert type="ClockToText">Default</convert>
			</widget>
			<widget source="global.CurrentTime" render="Label" position="1470,15" size="240,40" font="Regular;24" noWrap="1" halign="right" valign="bottom" foregroundColor="#00FFFFFF" backgroundColor="#1A0F0F0F" transparent="1">
				<convert type="ClockToText">Format:%A</convert>
			</widget>
			<widget source="global.CurrentTime" render="Label" position="1470,51" size="240,40" font="Regular;24" noWrap="1" halign="right" valign="bottom" foregroundColor="#00FFFFFF" backgroundColor="#1A0F0F0F" transparent="1">
				<convert type="ClockToText">Format:%e. %B</convert>
			</widget>
			<widget source="dheader0" render="Label" position="15,105" size="88,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Type
			<widget source="dheader1" render="Label" position="105,105" size="103,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # CAID
			<widget source="dheader2" render="Label" position="210,105" size="118,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Provid
			<widget source="dheader3" render="Label" position="330,105" size="268,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # ID
			<widget source="dheader4" render="Label" position="600,105" size="148,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Class
			<widget source="dheader5" render="Label" position="750,105" size="163,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Start Date
			<widget source="dheader6" render="Label" position="915,105" size="163,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Expire Date
			<widget source="dheader7" render="Label" position="1080,105" size="825,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Name
			<widget source="cheader0" render="Label" position="15,105" size="88,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # CAID
			<widget source="cheader1" render="Label" position="105,105" size="208,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # System
			<widget source="cheader2" render="Label" />  # Reshare (not used here)
			<widget source="cheader3" render="Label" />  # Hop (not used here)
			<widget source="cheader4" render="Label" />  # ShareID (not used here)
			<widget source="cheader5" render="Label" />  # RemoteID (not used here)
			<widget source="cheader6" render="Label" position="315,105" size="118,58" font="Regular;27" halign="left" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # ProvIDs
			<widget source="cheader7" render="Label" position="435,105" size="313,58" font="Regular;27" halign="left" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Providers
			<widget source="cheader8" render="Label" position="750,105" size="268,58" font="Regular;27" halign="left" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Nodes
			<widget source="cheader9" render="Label" position="1020,105" size="88,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Locals
			<widget source="cheader10" render="Label" position="1110,105" size="88,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Count
			<widget source="cheader11" render="Label" position="1200,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Hop1
			<widget source="cheader12" render="Label" position="1275,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Hop2
			<widget source="cheader13" render="Label" position="1350,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Hopx
			<widget source="cheader14" render="Label" position="1425,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Curr
			<widget source="cheader15" render="Label" position="1500,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Res0
			<widget source="cheader16" render="Label" position="1575,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Res1
			<widget source="cheader17" render="Label" position="1650,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Res2
			<widget source="cheader18" render="Label" position="1725,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Resx
			<widget source="cheader19" render="Label" position="1800,105" size="105,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />  # Reshare
			<parameters>
				<parameter name="OSCamInfoBGcolors" value="0x10fef2e6, 0x10f0f4e5" />
			</parameters>
			<widget source="entitleslist" render="Listbox" position="15,165" size="1890,828" backgroundColor="#10b3b3b3" enableWrapAround="1" scrollbarMode="showOnDemand" >
				<convert type="TemplatedMultiContent">
					{"templates":  # index 0 is backgroundcolor
						{	"default": (36, [
							MultiContentEntryText(pos=(0,0), size=(88,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=1),  # Type
							MultiContentEntryText(pos=(90,0), size=(103,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=2),  # CAID
							MultiContentEntryText(pos=(195,0), size=(118,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=3),  # Provid
							MultiContentEntryText(pos=(315,0), size=(268,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=4),  # ID
							MultiContentEntryText(pos=(585,0), size=(148,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=5),  # Class
							MultiContentEntryText(pos=(735,0), size=(163,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER|RT_WRAP, color=0x000000, backcolor=MultiContentTemplateColor(0), text=6),  # Start Date
							MultiContentEntryText(pos=(900,0), size=(163,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=7),  # Expire Date
							MultiContentEntryText(pos=(1065,0), size=(825,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER|RT_WRAP, color=0x000000, backcolor=MultiContentTemplateColor(0), text=8)  # Name
							]),
							"entitlements": (36, [  # index 3 to 6 (Reshare, Hop, ShareID, RemoteID) are not used here
							MultiContentEntryText(pos=(0,0), size=(88,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=1),  # Caid
							MultiContentEntryText(pos=(90,0), size=(208,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=2),  # System
							MultiContentEntryText(pos=(300,0), size=(118,36), font=0, flags=RT_HALIGN_LEFT|RT_VALIGN_CENTER|RT_ELLIPSIS, color=0x000000, backcolor=MultiContentTemplateColor(0), text=7),  # ProvIDs
							MultiContentEntryText(pos=(420,0), size=(313,36), font=0, flags=RT_HALIGN_LEFT|RT_VALIGN_CENTER|RT_ELLIPSIS, color=0x000000, backcolor=MultiContentTemplateColor(0), text=8),  # Providers
							MultiContentEntryText(pos=(735,0), size=(268,36), font=0, flags=RT_HALIGN_LEFT|RT_VALIGN_CENTER|RT_ELLIPSIS, color=0x000000, backcolor=MultiContentTemplateColor(0), text=9),  # Nodes
							MultiContentEntryText(pos=(1005,0), size=(88,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=10),  # Locals
							MultiContentEntryText(pos=(1095,0), size=(88,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=11),  # Count
							MultiContentEntryText(pos=(1185,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=12),  # Hop1
							MultiContentEntryText(pos=(1260,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=13),  # Hop2
							MultiContentEntryText(pos=(1335,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=14),  # Hopx
							MultiContentEntryText(pos=(1410,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=15),  # Curr
							MultiContentEntryText(pos=(1485,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=16),  # Res0
							MultiContentEntryText(pos=(1560,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=17),  # Res1
							MultiContentEntryText(pos=(1635,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=18),  # Res2
							MultiContentEntryText(pos=(1710,0), size=(73,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=19),  # Resx
							MultiContentEntryText(pos=(1785,0), size=(105,36), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=20)  # Reshare
							])
						},
						"fonts": [gFont("Regular",27)], "itemHeight":36
					}
				</convert>
			</widget>
			<widget source="key_blue" render="Label" foregroundColor="blue" backgroundColor="blue" position="1150,1010" size="10,65" objectTypes="key_blue,StaticText">
				<convert type="ConditionalShowHide" />
			</widget>
			<widget source="key_blue" render="Label" position="1170,1020" size="380,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" objectTypes="key_blue,StaticText">
				<convert type="ConditionalShowHide" />
			</widget>
			<widget source="key_OK" render="Label" position="1395,1020" size="60,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey">
				<convert type="ConditionalShowHide" />
			</widget>
			<widget source="key_detailed" render="Label" position="1470,1020" size="250,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey">
				<convert type="ConditionalShowHide" />
			</widget>
			<widget source="key_exit" render="Label" position="1730,1020" size="150,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
		</screen>"""

	def __init__(self, session, readeruser):
		self.readeruser = readeruser
		Screen.__init__(self, session)
		self.skinName = "OSCamEntitlements"
		self.setTitle(_("OSCamInfo: Entitlements for '%s'") % self.readeruser)
		self.dheaders = ["type", "CAID", "Provid", "ID", "Class", "Start Date", "Expire Date", "Name"]
		self.cheaders = ["CAID", "System", "Reshare", "Hop", "ShareID", "RemoteID", "ProvIDs", "Providers", "Nodes", "Locals", "Count", "Hop1", "Hop2", "Hopx", "Curr", "Res0", "Res1", "Res2", "Resx", "Reshare"]
		self.showall = False
		self.externalreader = False
		self.entitleslist = []
		for idx in range(len(self.dheaders)):
			self["dheader%s" % idx] = StaticText()
		for idx in range(len(self.cheaders)):
			self["cheader%s" % idx] = StaticText()
		self["entitleslist"] = List([])
		self["key_blue"] = StaticText()
		self["key_OK"] = StaticText()
		self["key_detailed"] = StaticText()
		self["key_exit"] = StaticText(_("Exit"))
		self["actions"] = HelpableActionMap(self, ["NavigationActions", "OkCancelActions", "ColorActions"], {
			"ok": (self.keyOk, _("Show all details")),
			"cancel": (self.exit, _("Close the screen")),
			"blue": (self.keyBlue, _("Show all"))
			}, prio=1, description=_("OSCamInfo Actions"))
		self.onLayoutFinish.append(self.onLayoutFinished)
		self.bgColors = parameters.get("OSCamInfoBGcolors", (0x10fcfce1, 0x10f1f6e6, 0x10e2e0ef))
		self.loop = eTimer()
		self.loop.callback.append(self._triggerEntitlementsUpdate)
		if config.oscaminfo.autoUpdate.value:
			self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def onLayoutFinished(self):
		self.showHideBlue()
		self.showHideKeyOk()
		self["entitleslist"].onSelectionChanged.append(self.showHideKeyOk)

		for idx in range(len(self.dheaders)):
			self["dheader%s" % idx].setText("")
		for idx in range(len(self.cheaders)):
			self["cheader%s" % idx].setText("")
		self._triggerEntitlementsUpdate()

	def _triggerEntitlementsUpdate(self):
		"""Trigger entitlements fetch in background thread"""
		callInThread(self._fetchEntitlements)

	def _fetchEntitlements(self):
		"""Fetch entitlements in background thread"""
		entitleslist = self.getJSONentitlements()
		if not entitleslist:
			entitleslist = self.getJSONstats()
		callFromThread(self._updateEntitlementsUI, entitleslist)

	def _updateEntitlementsUI(self, entitleslist):
		"""Update entitlements UI"""
		if not hasattr(self, "loop"):  # Screen.doClose clears instance attributes before a pending request may finish.
			return
		if entitleslist:
			if entitleslist[0][1] == "key":
				self["entitleslist"].style = "default"
				self.show_dheaders()
			elif len(entitleslist[0]) > 10:  # entitlements style has more columns
				self["entitleslist"].style = "entitlements"
				self.show_cheaders()
			else:
				self["entitleslist"].style = "default"
				self.show_dheaders()
		self["entitleslist"].updateList(entitleslist)
		self.setTitle(_("OSCamInfo: %s Entitlements for '%s'") % (len(entitleslist), self.readeruser))
		self.entitleslist = entitleslist
		self.showHideBlue()
		self.showHideKeyOk()
		if not entitleslist:
			self.loop.stop()

	def getJSONentitlements(self):
		entitleslist = []
		webifok, api, url, signstatus, result = self.openWebIF(part="entitlement", label=self.readeruser)  # read JSON-entitlements
		jsonData = self.parseWebIFJSON(result) if webifok else None
		if jsonData is not None:
			entitlements = jsonData.get("entitlements", [])
			if entitlements:
				bgcoloridx = 0
				na = _("n/a")
				for entitle in entitlements:
					etype = entitle.get("type", na)
					caid = entitle.get("caid", na)
					provid = entitle.get("provid", na)
					eid = entitle.get("id", na)
					eclass = entitle.get("class", na)
					startdate = entitle.get("startDate", "1999-01-01")[:10]
					expiredate = entitle.get("expireDate", "1999-01-01")[:10]
					name = entitle.get("name", na)
					bgcolor = self.bgColors[bgcoloridx]
					entitleslist.append((bgcolor, etype, caid, provid, eid, eclass, startdate, expiredate, name))
					bgcoloridx = (bgcoloridx + 1) % 2  # only the first 2 colors
		return entitleslist

	def getJSONstats(self):
		entitleslist = []
		webifok, api, url, signstatus, result = self.openWebIF()  # read JSON-status
		jsonData = self.parseWebIFJSON(result) if webifok else None
		if jsonData is not None:
			self.clients = jsonData.get("status", {}).get("client", [])
			bgcoloridx = 0
			na = _("n/a")
			for client in self.clients:
				if client.get("type", "") in ["p", "r"] and unquote_plus(client.get("rname_enc", "")) == self.readeruser:
					for entitle in client.get("connection", {}).get("entitlements", []):
						bgcolor = self.bgColors[bgcoloridx]
						caid = entitle.get("caid", "")
						if caid:  # emulator
							provid = entitle.get("provid", na)
							expiredate = entitle.get("exp", na)
							entitleslist.append((bgcolor, "key", caid, provid, "", "", "", expiredate, "", "", "", "", "", "", "", "", "", "", "", "", ""))
							bgcoloridx = (bgcoloridx + 1) % 2  # only the first 2 colors
						else:  # external reader
							self.externalreader = True
							entitleslist = self.getXMLentitlements()
		return entitleslist

	def getXMLentitlements(self):
		entitleslist = []
		webifok, api, url, signstatus, result = self.openWebIF(part="entitlement", label=self.readeruser, fmt="xml")  # read XML-entitlements
		if webifok and result:
			reader = XML(result).find("reader")
			bgcoloridx = 0
			for card in reader.find("cardlist").findall("card"):
				bgcolor = self.bgColors[bgcoloridx]
				shareid = card.find("shareid").text
				remoteid = card.find("remoteid").text
				caid = card.get("caid", "")
				system = card.get("system", "")
				reshare = card.get("reshare", "")
				hop = card.get("hop", "")
				providlist = []
				providerlist = []
				for provider in card.find("providers").findall("provider"):
					providlist.append(provider.get("provid", ""))
					providerlist.append(provider.text)
				provid = ", ".join(providlist)
				ptext = ", ".join(providerlist)
				nodelist = []
				for node in card.find("nodes").findall("node"):
					nodelist.append(node.text)
				ntext = ", ".join(nodelist)
				hoplist = []
				for client in self.clients:  # find according CAID in JSONstats-clients
					if client.get("request", {}).get("caid", "") == caid:
							for entitle in client.get("connection", {}).get("entitlements", []):
								for key in ["locals", "cccount", "ccchop1", "ccchop2", "ccchopx", "ccccurr", "cccres0", "cccres1", "cccres2", "cccresx", "cccreshare"]:
									hoplist.append(entitle.get(key, ""))
							break
				if hoplist:
					entitleslist.append(tuple([bgcolor, caid, system, reshare, hop, shareid, remoteid, provid, ptext, ntext] + hoplist))
				elif self.showall:
					hoplist = [""] * 11
					entitleslist.append(tuple([bgcolor, caid, system, reshare, hop, shareid, remoteid, provid, ptext, ntext] + hoplist))
				bgcoloridx = (bgcoloridx + 1) % 2  # only the first 2 colors
		return entitleslist

	def show_dheaders(self):
		for idx in range(len(self.cheaders)):
			self["cheader%s" % idx].setText("")
		for idx, dheader in enumerate(self.dheaders):
			self["dheader%s" % idx].setText(dheader)

	def show_cheaders(self):
		for idx in range(len(self.dheaders)):
			self["dheader%s" % idx].setText("")
		for idx, cheader in enumerate(self.cheaders):
			self["cheader%s" % idx].setText(cheader)

	def showHideBlue(self):
		if self.externalreader:
			if self.showall:
				self["key_blue"].setText(_("Active only"))
			else:
				self["key_blue"].setText(_("Show all"))
		else:
			self["key_blue"].setText("")

	def showHideKeyOk(self):
		if self.externalreader:
			self["key_OK"].setText(_("OK"))
			self["key_detailed"].setText(_("Show details"))
		else:
			self["key_OK"].setText("")
			self["key_detailed"].setText("")

	def keyBlue(self):
		if self.showall:
			self["key_exit"].setText(_("Active only"))
		else:
			self["key_exit"].setText(_("Show all"))
		self.showall = not self.showall
		self._triggerEntitlementsUpdate()

	def keyCallback(self):
		if config.oscaminfo.autoUpdate.value:
			self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def keyOk(self):
		entitlement = self.entitleslist[self["entitleslist"].getSelectedIndex()] if self.entitleslist else []
		if self.externalreader:
			self.loop.stop()
			self.session.openWithCallback(self.keyCallback, OSCamEntitleDetails, entitlement)

	def exit(self):
		self.loop.stop()
		self.close()


class OSCamEntitleDetails(Screen, OSCamGlobals):
	skin = """
		<screen name="OSCamEntitleDetails" position="center,center" size="765,1080" backgroundColor="#10101010" title="OSCam EntitleDetails" flags="wfNoBorder" resolution="1920,1080">
			<ePixmap pixmap="icons/OscamLogo.png" position="15,15" size="80,80" scale="1" alphatest="blend" />
			<widget source="Title" render="Label" position="105,15" size="660,60" font="Regular;40" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<eLabel text="CAID" position="15,105" size="88,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="System" position="105,105" size="178,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Reshare" position="285,105" size="118,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="Hop" position="405,105" size="73,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="ShareID" position="480,105" size="133,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<eLabel text="RemoteID" position="615,105" size="135,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="label0" render="Label" position="15,165" size="88,55" font="Regular;27" halign="center" valign="center" foregroundColor="black" backgroundColor="#10fef2e6" />  # CAID
			<widget source="label1" render="Label" position="105,165" size="178,55" font="Regular;27" halign="center" valign="center" foregroundColor="black" backgroundColor="#10fef2e6" />  # System
			<widget source="label2" render="Label" position="285,165" size="118,55" font="Regular;27" halign="center" valign="center" foregroundColor="black" backgroundColor="#10fef2e6" />  # Reshare
			<widget source="label3" render="Label" position="405,165" size="73,55" font="Regular;27" halign="center" valign="center" foregroundColor="black" backgroundColor="#10fef2e6" />  # Hop
			<widget source="label4" render="Label" position="480,165" size="133,55" font="Regular;27" halign="center" valign="center" foregroundColor="black" backgroundColor="#10fef2e6" />  # ShareID
			<widget source="label5" render="Label" position="615,165" size="135,55" font="Regular;27" halign="center" valign="center" foregroundColor="black" backgroundColor="#10fef2e6" />  # RemoteID
			<eLabel text="ProvIDs" position="15,225" size="735,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="ProvIDlist" render="Listbox" position="15,285" size="735,195" font="Regular;27" itemHeight="40" foregroundColor="black" backgroundColor="#10fef2e6" foregroundColorSelected="black" backgroundColorSelected="#10fef2e6" halign="center" valign="center" scrollbarMode="showOnDemand" >
				<convert type="StringList" />
			</widget>
			<eLabel text="Providers" position="15,485" size="735,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="Providerlist" render="Listbox" position="15,545" size="735,195" font="Regular;27" itemHeight="40" foregroundColor="black" backgroundColor="#10fef2e6" foregroundColorSelected="black" backgroundColorSelected="#10fef2e6" halign="center" valign="center" scrollbarMode="showOnDemand" >
				<convert type="StringList" />
			</widget>
			<eLabel text="Nodes" position="15,745" size="735,58" font="Regular;27" halign="center" valign="center" foregroundColor="white" backgroundColor="#105a5a5a" />
			<widget source="Nodelist" render="Listbox" position="15,805" size="735,195" font="Regular;27" itemHeight="40" foregroundColor="black" backgroundColor="#10fef2e6" foregroundColorSelected="black" backgroundColorSelected="#10fef2e6" halign="center" valign="center" scrollbarMode="showOnDemand" >
				<convert type="StringList" />
			</widget>
			<widget source="key_exit" render="Label" position="570,1020" size="150,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
		</screen>
		"""

	def __init__(self, session, entitlement):
		def splitParts(slist, count):
			nlist = []
			for element in [slist[count * i:count * (i + 1)] for i in range(int(len(slist) / count + 1))]:
				elemstr = ", ".join(element)
				if elemstr:
					nlist.append(elemstr)
			return nlist

		Screen.__init__(self, session)
		self.skinName = "OSCamEntitleDetails"
		entitlelen = len(entitlement)
		self.setTitle(_("Entitlements for 'CAID %s'") % entitlement[1] if entitlelen else _("n/a"))
		for idx in range(len(entitlement)):
			if (idx + 1) < entitlelen:
				self["label%s" % idx] = StaticText(entitlement[idx + 1])
		self["ProvIDlist"] = List((splitParts(entitlement[7].split(", "), 6)) if entitlelen else _("n/a"))
		self['ProvIDlist'].selectionEnabled(0)
		self["Providerlist"] = List((splitParts(entitlement[8].split(", "), 2)) if entitlelen else _("n/a"))
		self['Providerlist'].selectionEnabled(0)
		self["Nodelist"] = List((splitParts(entitlement[9].split(", "), 2)) if entitlelen else _("n/a"))
		self['Nodelist'].selectionEnabled(0)
		self["key_exit"] = StaticText(_("Exit"))
		self["actions"] = HelpableActionMap(self, ["OkCancelActions"], {
			"ok": (self.close, _("Close the screen")),
			"cancel": (self.close, _("Close the screen")),
			}, prio=1, description=_("OSCamInfo Actions"))


class OSCamInfoCapability(Screen, OSCamGlobals):
	skin = """
		<screen name="OSCamInfoCapability" position="center,center" size="1920,1080" backgroundColor="#10101010" title="OSCamInfo Capabilities" flags="wfNoBorder" resolution="1920,1080">
			<widget source="Title" render="Label" position="15,15" size="1905,60" font="Regular;40" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<widget source="global.CurrentTime" render="Label" position="1635,15" size="260,60" font="Regular;40" halign="right" valign="center" foregroundColor="#0092CBDF" backgroundColor="#10101010">
				<convert type="ClockToText">Format:%H:%M:%S</convert>
			</widget>
			<widget name="captext" position="15,70" size="1890,995" font="Fixed;24" halign="left" valign="top" padding="10,0,10,0" foregroundColor="black" backgroundColor="#ECEAF6" noWrap="0" scrollbarMode="showOnDemand" scrollbarForegroundColor="black" />
		</screen>
		"""

	def __init__(self, session):
		Screen.__init__(self, session)
		self.skinName = "OSCamInfoCapability"
		self.setTitle(_("OSCamInfo: Capabilities"))
		self["captext"] = ScrollLabel(_("<no capabilities found>"))
		self["actions"] = HelpableActionMap(self, ["NavigationActions", "OkCancelActions"], {
			"ok": (self.exit, _("Close the screen")),
			"cancel": (self.exit, _("Close the screen")),
			"pageUp": (self.keyPageUp, _("Move up a page")),
			"up": (self.keyPageUp, _("Move up a page")),
			"down": (self.keyPageDown, _("Move down a page")),
			"pageDown": (self.keyPageDown, _("Move down a page"))
			}, prio=1, description=_("OSCamInfo Capability Actions"))
		self.onLayoutFinish.append(self.onLayoutFinished)

	def onLayoutFinished(self):
		self.displayCapabilities()

	def displayCapabilities(self):
		capok, result = self.getCapabilities()
		if capok:
			self["captext"].setText(result)
			self["captext"].moveTop()
		else:
			self["captext"].setText(_("Unexpected error accessing WebIF: %s" % result))

	def keyPageDown(self):
		self["captext"].pageDown()

	def keyPageUp(self):
		self["captext"].pageUp()

	def exit(self):
		self.close()


class OSCamInfoDetails(Screen, OSCamGlobals):
	skin = """
		<screen name="OSCamInfoDetails" position="center,center" size="1300,1000" backgroundColor="#10101010" title="OSCamInfo Details" flags="wfNoBorder" resolution="1920,1080">
			<widget source="Title" render="Label" position="15,15" size="1270,60" font="Regular;40" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<widget name="detailtext" position="15,85" size="1270,825" font="Regular;28" halign="left" valign="top" foregroundColor="black" backgroundColor="#ECEAF6" splitPosition="340" splitSeparated="1" splitCharacter="|" splitMargin="10" scrollbarMode="showOnDemand" scrollbarForegroundColor="black" />
			<eLabel name="red" position="20,925" size="10,65" backgroundColor="red" zPosition="1" />
			<eLabel name="green" position="295,925" size="10,65" backgroundColor="green" zPosition="1" />
			<eLabel name="yellow" position="570,925" size="10,65" backgroundColor="yellow" zPosition="1" />
			<widget source="key_red" render="Label" position="40,935" size="245,42" font="Regular;28" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_green" render="Label" position="315,935" size="245,42" font="Regular;28" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_yellow" render="Label" position="590,935" size="245,42" font="Regular;28" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_exit" render="Label" position="1135,935" size="150,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
		</screen>
		"""

	def __init__(self, session, client, name):
		Screen.__init__(self, session)
		self.skinName = "OSCamInfoDetails"
		self.setTitle(_("OSCamInfo: Details for '%s'") % name)
		self.client = client
		self.name = name
		self.detailsClosed = False
		self.fetchInProgress = False
		clientType = client.get("type", "")
		self.isReader = clientType in ["p", "r"]
		self.canDisconnect = clientType == "c" and "dvbapi" not in client.get("protocol", "").lower()  # OSCam refuses to disconnect DVB-API.
		self["detailtext"] = ScrollLabel()
		self["key_red"] = StaticText(_("Disconnect") if self.canDisconnect else "")
		self["key_green"] = StaticText(_("Restart reader") if self.isReader else "")
		self["key_yellow"] = StaticText(_("Readers/Users"))
		self["key_exit"] = StaticText(_("Exit"))
		self["actions"] = HelpableActionMap(self, ["NavigationActions", "OkCancelActions", "ColorActions"], {
			"ok": (self.close, _("Close the screen")),
			"cancel": (self.close, _("Close the screen")),
			"red": (self.keyDisconnect, _("Disconnect this client")),
			"green": (self.keyRestartReader, _("Restart this reader")),
			"yellow": (self.keySwitchList, _("Enable or disable readers and users")),
			"pageUp": (self["detailtext"].goPageUp, _("Move up a page")),
			"up": (self["detailtext"].goLineUp, _("Move up a line")),
			"down": (self["detailtext"].goLineDown, _("Move down a line")),
			"pageDown": (self["detailtext"].goPageDown, _("Move down a page"))
			}, prio=1, description=_("OSCamInfo Details Actions"))
		self["actions"].setEnabledAction("red", self.canDisconnect)
		self["actions"].setEnabledAction("green", self.isReader)
		self.loop = eTimer()
		self.loop.callback.append(self._triggerUpdate)
		self.onClose.append(self.closeDetails)
		self.onLayoutFinish.append(self.onLayoutFinished)

	def onLayoutFinished(self):
		self.showDetails()
		if config.oscaminfo.autoUpdate.value:
			self.loop.start(config.oscaminfo.autoUpdate.value * 1000, False)

	def showDetails(self):
		def duration(seconds):
			return str(timedelta(seconds=int(float(seconds)))) if seconds else ""

		request = self.client.get("request", {})
		times = self.client.get("times", {})
		connection = self.client.get("connection", {})
		history = [int(x) for x in request.get("ecmhistory", "").split(",") if x.strip().isdigit()]
		answers = [x for x in history if x > 0]
		caid = request.get("caid", "")
		ecmTime = request.get("ecmtime", "")
		details = [
			(_("Status"), connection.get("status", "")),
			(_("Description"), self.client.get("desc", "")),
			(_("Protocol"), self.client.get("protocol", "")),
			(_("IP address"), self.hideText(connection.get("ip", ""))),
			(_("Port"), connection.get("port", "")),
			(_("Channel"), request.get("chname", "")),
			(_("Provider"), request.get("chprovider", "")),
			(_("CAID:ProvID"), f"{caid}:{request.get('provid', '')}" if caid.strip("0") else ""),
			(_("Service ID"), request.get("srvid", "") if caid.strip("0") else ""),
			(_("Answered by"), self.hideText(request.get("answered", ""))),
			(_("ECM time"), f"{ecmTime} ms" if ecmTime.isdigit() and int(ecmTime) else ""),
			(_("ECM min / avg / max"), f"{min(answers)} / {sum(answers) // len(answers)} / {max(answers)} ms" if answers else ""),
			(_("Loadbalancer value"), request.get("lbvalue", "") if self.isReader else ""),
			(_("Online"), duration(times.get("online", ""))),
			(_("Idle"), duration(times.get("idle", ""))),
			(_("Last ECM times"), ", ".join(str(x) for x in history) if answers else "")
		]
		detailText = self["detailtext"]
		position = detailText.currentPosition
		detailText.setText("\n".join(f"{label}|{value}" for label, value in details if value))
		detailText.setPos(position)

	def _triggerUpdate(self):
		self._request()

	def _request(self, params=None):
		"""Fetch the status in background thread, params are the parameters of an action"""
		def fetchStatus():
			webifok, client, readOnly, message = False, None, False, ""
			try:
				webifok, client, readOnly, message = self.fetchClient(current)
				if params and webifok and not readOnly and (client or self.isReader):  # Many versions execute the command even if the WebIF is read only.
					webifok, client, readOnly, message = self.fetchClient(current, params)
			finally:
				callFromThread(self._statusReceived, params is not None, webifok, client, readOnly, message)

		current = self.client
		if params or not self.fetchInProgress:
			self.fetchInProgress = True
			callInThread(fetchStatus)

	def fetchClient(self, current, params=None):
		webifok, api, url, signstatus, result = self.openWebIF(params=params)
		if not webifok:
			return False, None, False, result.decode("UTF-8", "ignore")
		jsonData = self.parseWebIFJSON(result, (api or "").removesuffix("api"))
		if jsonData is None:
			return False, None, False, _("Invalid JSON response from WebIF. Status information may be out of date.")
		return True, self.findClient(current, jsonData.get("status", {}).get("client", [])), str(jsonData.get("readonly", "0")) == "1", ""

	def findClient(self, current, clients):
		keys = ("type", "rname_enc") if current.get("type", "") in ["p", "r"] else ("thid",)  # A restarted reader has a new thread.
		return next((client for client in clients if all(client.get(key) == current.get(key) for key in keys)), None)

	def _statusReceived(self, isAction, webifok, client, readOnly, message):
		if getattr(self, "detailsClosed", True):
			return
		self.fetchInProgress = False
		if client:
			self.client = client
			self.showDetails()
		if isAction:
			if not webifok:
				self.session.open(MessageBox, _("Unexpected error accessing WebIF: %s") % message, MessageBox.TYPE_ERROR, timeout=5)
			elif readOnly:
				self.session.open(MessageBox, _("The command was not executed: the WebIF is read only."), MessageBox.TYPE_ERROR, timeout=5)
			elif self.canDisconnect:
				self.close()

	def keyDisconnect(self):
		def disconnectCallback(answer):
			if answer:
				self._request({"action": "kill", "threadid": self.client.get("thid", "").removeprefix("id_")})

		if self.canDisconnect:
			self.session.openWithCallback(disconnectCallback, MessageBox, _("Do you really want to disconnect '%s'?") % self.name, MessageBox.TYPE_YESNO, timeout=10, default=False)

	def keyRestartReader(self):
		def restartCallback(answer):
			if answer:
				self._request({"action": "restart", "label": self.name})

		if self.isReader:
			self.session.openWithCallback(restartCallback, MessageBox, _("Do you really want to restart the reader '%s'?") % self.name, MessageBox.TYPE_YESNO, timeout=10, default=False)

	def keySwitchList(self):
		self.session.open(OSCamInfoSwitchList)

	def closeDetails(self):
		self.detailsClosed = True
		self.loop.stop()


class OSCamInfoSwitchList(Screen, OSCamGlobals):
	COLOR_ENABLED = 0x10e6f6e6
	COLOR_DISABLED = 0x10d0d0d0

	skin = """
		<screen name="OSCamInfoSwitchList" position="center,center" size="1300,1000" backgroundColor="#10101010" title="OSCamInfo Readers and Users" flags="wfNoBorder" resolution="1920,1080">
			<widget source="Title" render="Label" position="15,15" size="1270,60" font="Regular;40" halign="center" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<widget source="switchlist" render="Listbox" position="15,85" size="1270,825" backgroundColor="#10b3b3b3" enableWrapAround="1" scrollbarMode="showOnDemand">
				<convert type="TemplatedMultiContent">
					{"template": [  # index 0 is backgroundcolor
					MultiContentEntryText(pos=(0,0), size=(498,53), font=0, flags=RT_HALIGN_LEFT|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=1),  # name
					MultiContentEntryText(pos=(500,0), size=(248,53), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=2),  # protocol
					MultiContentEntryText(pos=(750,0), size=(318,53), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=3),  # status
					MultiContentEntryText(pos=(1070,0), size=(200,53), font=0, flags=RT_HALIGN_CENTER|RT_VALIGN_CENTER, color=0x000000, backcolor=MultiContentTemplateColor(0), text=4)  # enabled
					], "fonts": [gFont("Regular",27)], "itemHeight":55
					}
				</convert>
			</widget>
			<eLabel name="green" position="20,925" size="10,65" backgroundColor="green" zPosition="1" />
			<eLabel name="yellow" position="320,925" size="10,65" backgroundColor="yellow" zPosition="1" />
			<widget source="key_green" render="Label" position="40,935" size="270,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_yellow" render="Label" position="340,935" size="270,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_exit" render="Label" position="1135,935" size="150,42" font="Regular;30" halign="center" valign="center" foregroundColor="black" backgroundColor="grey" />
		</screen>
		"""

	def __init__(self, session):
		Screen.__init__(self, session)
		self.skinName = "OSCamInfoSwitchList"
		self.listClosed = False
		self.requestInProgress = False
		self.showUsers = False
		self.keepSelection = False
		self.entries = []  # (name, protocol, status, enabled)
		self["switchlist"] = List([])
		self["key_green"] = StaticText()
		self["key_yellow"] = StaticText()
		self["key_exit"] = StaticText(_("Exit"))
		self["actions"] = HelpableActionMap(self, ["OkCancelActions", "ColorActions"], {
			"cancel": (self.close, _("Close the screen")),
			"green": (self.keySwitch, _("Enable or disable the selected entry")),
			"yellow": (self.keyMode, _("Change between readers and users"))
			}, prio=1, description=_("OSCamInfo Readers and Users Actions"))
		self.onClose.append(self.closeList)
		self.onLayoutFinish.append(self.onLayoutFinished)

	def onLayoutFinished(self):
		self["switchlist"].onSelectionChanged.append(self.updateKeys)
		self._request()

	def updateKeys(self):
		entry = self.getEntry()
		self["key_green"].setText((_("Disable") if entry[3] else _("Enable")) if entry else "")
		self["key_yellow"].setText(_("Readers") if self.showUsers else _("Users"))

	def updateTitle(self):
		self.setTitle(f"OSCamInfo: {_('Users') if self.showUsers else _('Readers')} ({sum(1 for entry in self.entries if entry[3])}/{len(self.entries)})")

	def getEntry(self):
		index = self["switchlist"].getSelectedIndex() or 0
		return self.entries[index] if 0 <= index < len(self.entries) else None

	def _request(self, name=None, enable=False):
		"""Fetch the list in background thread, enable or disable an entry before"""
		def fetchList():
			success, readOnly, entries = False, False, _("Invalid response from WebIF.")
			try:
				fetch = self.fetchUsers if showUsers else self.fetchReaders
				success, readOnly, entries = fetch()
				if name is not None and success and not readOnly:  # Many versions execute the command even if the WebIF is read only.
					success, readOnly, entries = fetch({"action": "enable" if enable else "disable", "user" if showUsers else "label": name})
			finally:
				callFromThread(self._listReceived, showUsers, name, enable, success, readOnly, entries)

		showUsers = self.showUsers
		if not self.requestInProgress:
			self.requestInProgress = True
			callInThread(fetchList)

	def fetchReaders(self, params=None):
		webifok, api, url, signstatus, result = self.openWebIF(part="readerlist", params=params)
		if not webifok:
			return False, False, result.decode("UTF-8", "ignore")
		jsonData = self.parseWebIFJSON(result, (api or "").removesuffix("api"))
		if jsonData is None:
			return False, False, _("Invalid response from WebIF.")
		entries = []
		for reader in jsonData.get("readers", []):
			status = HTML_TAG.sub("", reader.get("status", "")).strip()
			entries.append((unquote_plus(reader.get("label", "")), reader.get("protocol", ""), status, str(reader.get("enabled", "1")) == "1"))
		names = [entry[0] for entry in entries]
		entries += [entry for entry in self.fetchConfiguredReaders((api or "").removesuffix("api")) if entry[0] not in names]
		return True, str(jsonData.get("readonly", "0")) == "1", entries

	def fetchConfiguredReaders(self, cam):  # Some versions do not list the disabled readers.
		readers = []
		success, text = self.readConfigFile(f"{cam}.server")
		for line in text.splitlines() if success else []:
			line = line.strip()
			option, separator, value = (x.strip() for x in line.partition("="))
			if line.lower() == "[reader]":
				readers.append({})
			elif line.startswith("["):
				readers.append(None)
			elif readers and readers[-1] is not None and separator:
				readers[-1][option.lower()] = value
		return [(reader["label"], reader.get("protocol", ""), "", (reader.get("enable") or "1") != "0") for reader in readers if reader and reader.get("label")]

	def fetchUsers(self, params=None):
		webifok, api, url, signstatus, result = self.openWebIF(part="userstats", fmt="html", params=params)
		if not webifok:
			return False, False, result.decode("UTF-8", "ignore")
		try:
			xml = XML(CONTROL_CHARACTERS.sub("", result.decode("UTF-8", "replace")))
		except ParseError:
			return False, False, _("Invalid response from WebIF.")
		entries = []
		for user in xml.iter("user"):
			status = user.get("status", "")
			entries.append((user.get("name", ""), user.get("protocol", ""), status.replace("(disabled)", "").strip(), "disabled" not in status))
		return True, xml.get("readonly", "0") == "1", entries

	def _listReceived(self, showUsers, name, enable, success, readOnly, entries):
		if getattr(self, "listClosed", True):  # Screen.doClose clears instance attributes before a pending request may finish.
			return
		self.requestInProgress = False
		if showUsers != self.showUsers:  # The user changed the list in the meantime.
			self._request()
			return
		if success:
			self.entries = entries
			switchList = [(self.COLOR_ENABLED if entry[3] else self.COLOR_DISABLED, f" {entry[0]}", entry[1], entry[2], _("Enabled") if entry[3] else _("Disabled")) for entry in entries]
			if switchList and self.keepSelection:
				self["switchlist"].updateList(switchList)
			else:
				self["switchlist"].setList(switchList)
				self["switchlist"].setIndex(0)
				self.keepSelection = True
			self.updateTitle()
			self.updateKeys()
		if not success:
			message = _("Unexpected error accessing WebIF: %s") % entries
		elif name is not None and readOnly:
			message = _("The command was not executed: the WebIF is read only.")
		elif name is not None and (name, enable) not in [(entry[0], entry[3]) for entry in entries]:
			message = _("'%s' was not changed.") % name
		else:
			return
		self.session.open(MessageBox, message, MessageBox.TYPE_ERROR, timeout=5)

	def keySwitch(self):
		def switchCallback(answer):
			if answer:
				self._request(entry[0], not entry[3])

		entry = self.getEntry()
		if entry and not self.requestInProgress:
			if entry[3]:
				self.session.openWithCallback(switchCallback, MessageBox, _("Do you really want to disable '%s'?") % entry[0], MessageBox.TYPE_YESNO, timeout=10, default=False)
			else:
				switchCallback(True)

	def keyMode(self):
		self.showUsers = not self.showUsers
		self.entries = []
		self.keepSelection = False
		self.updateTitle()
		self.updateKeys()
		self._request()

	def closeList(self):
		self.listClosed = True


class OSCamInfoLog(Screen, OSCamGlobals):
	MAX_LINES = 300  # More than the default history of OSCam (loghistorylines = 256).
	DEFAULT_INTERVAL = 5  # Seconds, used when the automatic update is disabled in the settings and the user starts it here.

	skin = """
		<screen name="OSCamInfoLog" position="center,center" size="1920,1080" backgroundColor="#10101010" title="OSCamInfo Log" flags="wfNoBorder" resolution="1920,1080">
			<widget source="Title" render="Label" position="15,15" size="1605,60" font="Regular;40" halign="left" valign="center" foregroundColor="white" backgroundColor="#10101010" />
			<widget source="global.CurrentTime" render="Label" position="1635,15" size="260,60" font="Regular;40" halign="right" valign="center" foregroundColor="#0092CBDF" backgroundColor="#10101010">
				<convert type="ClockToText">Format:%H:%M:%S</convert>
			</widget>
			<widget name="logtext" position="15,85" size="1890,910" font="Regular;24" halign="left" valign="top" padding="10,0,10,0" foregroundColor="black" backgroundColor="#ECEAF6" noWrap="0" scrollbarMode="showOnDemand" scrollbarForegroundColor="black" />
			<eLabel name="red" position="20,1010" size="10,65" backgroundColor="red" zPosition="1" />
			<eLabel name="green" position="320,1010" size="10,65" backgroundColor="green" zPosition="1" />
			<eLabel name="yellow" position="620,1010" size="10,65" backgroundColor="yellow" zPosition="1" />
			<widget source="key_red" render="Label" position="40,1020" size="270,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_green" render="Label" position="340,1020" size="270,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
			<widget source="key_yellow" render="Label" position="640,1020" size="270,42" font="Regular;30" halign="left" valign="center" foregroundColor="grey" />
		</screen>
		"""

	def __init__(self, session):
		Screen.__init__(self, session)
		self.skinName = "OSCamInfoLog"
		self.logClosed = False
		self.fetchInProgress = False
		self.isOnline = True
		self.lastLog = []  # Last answer of the WebIF, used to find the new lines.
		self.logLines = []
		self.filterText = ""
		self.isLive = bool(config.oscaminfo.autoUpdateLog.value)
		self["logtext"] = ScrollLabel(_("<no log found>"))
		self["key_red"] = StaticText(_("Clear"))
		self["key_green"] = StaticText()
		self["key_yellow"] = StaticText(_("Filter"))
		self["actions"] = HelpableActionMap(self, ["NavigationActions", "OkCancelActions", "ColorActions"], {
			"ok": (self.exit, _("Close the screen")),
			"cancel": (self.exit, _("Close the screen")),
			"red": (self.keyClear, _("Clear the lines shown on the screen")),
			"green": (self.keyLive, _("Pause or continue the automatic update")),
			"yellow": (self.keyFilter, _("Show only the lines with a given text")),
			"top": (self["logtext"].goTop, _("Move to the first line / screen")),
			"pageUp": (self["logtext"].goPageUp, _("Move up a page")),
			"left": (self["logtext"].goPageUp, _("Move up a page")),
			"up": (self["logtext"].goLineUp, _("Move up a line")),
			"down": (self["logtext"].goLineDown, _("Move down a line")),
			"right": (self["logtext"].goPageDown, _("Move down a page")),
			"pageDown": (self["logtext"].goPageDown, _("Move down a page")),
			"bottom": (self["logtext"].goBottom, _("Move to the last line / screen"))
			}, prio=1, description=_("OSCamInfo Log Actions"))
		self.loop = eTimer()
		self.loop.callback.append(self._triggerLogUpdate)
		self.onClose.append(self.closeLog)
		self.onLayoutFinish.append(self.onLayoutFinished)
		self.updateState()

	def onLayoutFinished(self):
		self.updateLoop()
		self._triggerLogUpdate()

	def updateLoop(self):
		self.loop.stop()
		if self.isLive:
			self.loop.start((config.oscaminfo.autoUpdateLog.value or self.DEFAULT_INTERVAL) * 1000, False)

	def updateState(self):  # The state is shown in the title, so every skin has it.
		state = []
		if not self.isOnline:
			state.append(_("Offline"))
		elif not self.isLive:
			state.append(_("Paused"))
		if self.filterText:
			state.append(f"{_('Filter')}: {self.filterText}")
		title = _("OSCamInfo: Log")
		self.setTitle(f"{title} ({', '.join(state)})" if state else title)
		self["key_green"].setText(_("Pause") if self.isLive else _("Continue"))

	def _triggerLogUpdate(self):
		"""Trigger log fetch in background thread"""
		def fetchLog():
			logok, result = False, ""
			try:
				logok, result = self.updateLog()
			finally:
				callFromThread(self._updateLogUI, logok, result)

		if not self.fetchInProgress:
			self.fetchInProgress = True
			callInThread(fetchLog)

	def _updateLogUI(self, logok, result):
		"""Update log UI"""
		if getattr(self, "logClosed", True):  # Screen.doClose clears instance attributes before a pending request may finish.
			return
		self.fetchInProgress = False
		if logok != self.isOnline:
			self.isOnline = logok
			self.updateState()
		if logok:
			lines = [line.strip() for line in result.splitlines() if line.strip() and line != "<no log found>"]
			newLines = self.getNewLines(self.lastLog, lines)
			self.lastLog = lines
			if newLines:
				logLines = self.logLines + newLines
				self.logLines = logLines[-self.MAX_LINES:]
				self.showLog(removedLines=logLines[:-self.MAX_LINES])
		elif not self.logLines:
			self["logtext"].setText(_("Unexpected error accessing WebIF: %s") % result)

	def getNewLines(self, oldLines, lines):  # The last lines of the previous answer are the first ones of this answer.
		for size in range(min(len(oldLines), len(lines)), 0, -1):
			if oldLines[-size:] == lines[:size]:
				return lines[size:]
		return lines

	def filterLines(self, lines):
		filterText = self.filterText.lower()
		return [line for line in lines if filterText in line.lower()]

	def getLinesHeight(self, lines, logText):  # Long lines are wrapped, so measure them like ScrollLabel does.
		if not lines:
			return 0
		width = logText.leftText.size().width()
		return eLabel.calculateTextSize(logText.getFont(), self.colorizeLog(lines, logText), eSize(width, 10000), not logText.lineWrap).height()

	def showLog(self, moveBottom=False, removedLines=None):
		logText = self["logtext"]
		if moveBottom or logText.isAtLastPage():
			position = None
		else:  # Do not move the text while the user is reading older lines, also when lines are removed at the top.
			position = logText.currentPosition - self.getLinesHeight(self.filterLines(removedLines or []), logText)
		lines = self.filterLines(self.logLines)
		logText.setText(self.colorizeLog(lines, logText) if lines else _("<no log found>"))
		if position is None:
			logText.goBottom()
		else:
			logText.setPos(position)

	def keyClear(self):
		self.logLines = []
		self.showLog()

	def keyLive(self):
		self.isLive = not self.isLive
		self.updateState()
		self.updateLoop()
		if self.isLive:
			self._triggerLogUpdate()

	def keyFilter(self):
		def filterCallback(text):
			if text is not None:
				self.filterText = text.strip()
				self.updateState()
				self.showLog(moveBottom=True)

		self.session.openWithCallback(filterCallback, VirtualKeyBoard, title=_("Show only the lines with this text (empty for all):"), text=self.filterText)

	def closeLog(self):
		self.logClosed = True
		self.loop.stop()

	def exit(self):
		self.close()


class OSCamInfoSetup(Setup):
	def __init__(self, session):
		self.status = None
		self.oldIP = config.oscaminfo.ip.value
		Setup.__init__(self, session, setup="OSCamInfoSetup")

	def selectionChanged(self):
		Setup.selectionChanged(self)
		self.validate()

	def changedEntry(self):
		Setup.changedEntry(self)
		self.validate()

	def validate(self):
		footnote = None
		value = config.oscaminfo.ip.value
		if self.getCurrentItem() == config.oscaminfo.ip and self.oldIP != value:
			if not (all(x.isalnum() or x in ".-" for x in value) and any(x.isalpha() for x in value)):  # Not a hostname, so it must be an IP address.
				try:
					ip_address(value)
				except ValueError:
					footnote = _("IP address is invalid!")
			self.setFootnote(footnote)
			self.status = footnote

	def keySave(self):
		def keySaveCallback(result):
			Setup.keySave(self)
		if config.oscaminfo.ip.value != self.oldIP:
			try:
				getaddrinfo(config.oscaminfo.ip.value, config.oscaminfo.port.value)
				self.status = None
			except gaierror:
				self.status = _("Hostname cannot be resolved to IP address!")
		if self.status:
			self.session.openWithCallback(keySaveCallback, MessageBox, self.status, type=MessageBox.TYPE_WARNING)
		else:
			Setup.keySave(self)


class OscamInfoMenu(OSCamInfo):
	def __init__(self, session):
		print("[OscamInfoMenu] Warning: OscamInfoMenu has been deprecated, use OSCamInfo instead!")
		OSCamInfo.__init__(self, session)
