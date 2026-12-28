from os import W_OK, access
from os.path import exists, join
from time import sleep

from enigma import eAVControl, gMainDC, getDesktop, getGraphicsInfo

from Components.config import ConfigBoolean, ConfigEnableDisable, ConfigInteger, ConfigNothing, ConfigOnOff, ConfigSelection, ConfigSelectionInteger, ConfigSelectionNumber, ConfigSlider, ConfigSubDict, ConfigSubsection, ConfigText, ConfigYesNo, NoSave, config, configfile
from Components.SystemInfo import BoxInfo
from Tools.CList import CList
from Tools.Directories import fileReadLine, fileWriteLine

MODULE_NAME = __name__.split(".")[-1]
AMLOGIC = BoxInfo.getItem("AmlogicFamily")
MACHINEBUILD = BoxInfo.getItem("machinebuild")
AMLOGIC_SM1 = BoxInfo.getItem("AmlogicSM1")
DREAM_AMLOGIC_SM1 = AMLOGIC_SM1 or BoxInfo.getItem("DreamOneTwo")

config.av = ConfigSubsection()
config.av.edid_override = ConfigYesNo(default=False)


def useOSDPositionAxis():
	return getGraphicsInfo().get("backend", "") == "e2egl" or eAVControl.getInstance().hasVideoAxis()


def resetDreamNextGenOSDPositionIfStale(limits):
	if MACHINEBUILD not in ("dreamone", "dreamtwo") or getGraphicsInfo().get("backend", "") != "e2egl":
		return
	width = max(1, limits[2])
	height = max(1, limits[3])
	if config.osd.dst_width.value < int(width * 0.85) or config.osd.dst_height.value < int(height * 0.85):
		config.osd.dst_left.setValue(limits[0])
		config.osd.dst_top.setValue(limits[1])
		config.osd.dst_width.setValue(limits[2])
		config.osd.dst_height.setValue(limits[3])
		print(f"[AVSwitch] Reset stale DreamNextGen OSD position to '{limits[0]} {limits[1]} {limits[2]} {limits[3]}'.")


def InitAVSwitch():
	def setUnsupportModes(configElement):
		avSwitch.readPreferredModes()
		avSwitch.createConfig()
		print(f"[AVSwitch] Setting EDID override to '{configElement.value}'.")

	config.av.edid_override.addNotifier(setUnsupportModes)
	config.av.yuvenabled = ConfigBoolean(default=MACHINEBUILD != "vuduo")
	config.av.osd_alpha = ConfigSlider(default=255, increment=5, limits=(20, 255))  # Make OpenATV compatible with some plugins who still use config.av.osd_alpha.
	config.av.autores = ConfigSelection(default="disabled", choices=[
		("disabled", _("Disabled")),
		("simple", _("Simple")),
		("native", _("Native")),
		("all", _("All resolutions")),
		("hd", _("Only HD"))
	])
	config.av.autores_preview = NoSave(ConfigYesNo(default=False))
	config.av.autores_1080i_deinterlace = ConfigYesNo(default=False)
	choiceList = [  # First value <= 720p, second value > 720p.
		("24,24", "24p/24p"),  # These display values do not require translation.
		("24,25", "24p/25p"),
		("24,30", "24p/30p"),
		("24,50", "24p/50p"),
		("24,60", "24p/60p"),
		("25,24", "25p/24p"),
		("30,24", "30p/24p"),
		("50,24", "50p/24p"),
		("60,24", "60p/24p"),
		("25,25", "25p/25p"),
		("25,30", "25p/30p"),
		("25,50", "25p/50p"),
		("25,60", "25p/60p"),
		("30,25", "30p/25p"),
		("50,25", "50p/25p"),
		("60,25", "60p/25p"),
		("30,30", "30p/30p"),
		("30,50", "30p/50p"),
		("30,60", "30p/60p"),
		("50,30", "50p/30p"),
		("60,30", "60p/30p"),
		("50,50", "50p/50p"),
		("50,60", "50p/60p"),
		("60,50", "60p/50p"),
		("60,60", "60p/60p")
	]
	config.av.autores_24p = ConfigSelection(default="50,24", choices=choiceList)
	config.av.autores_25p = ConfigSelection(default="50,25", choices=choiceList)
	config.av.autores_30p = ConfigSelection(default="60,30", choices=choiceList)
	config.av.autores_unknownres = ConfigSelection(default="next", choices=[
		("next", _("Next higher resolution")),
		("highest", _("Highest resolution"))
	])
	choiceList = []
	for timeout in range(5, 16):
		choiceList.append((timeout, ngettext("%d Second", "%d Seconds", timeout) % timeout))
	config.av.autores_label_timeout = ConfigSelection(default=5, choices=[(0, _("Not Shown"))] + choiceList)
	config.av.autores_delay = ConfigSelectionNumber(min=0, max=3000, stepwidth=50, default=400, wraparound=True)
	config.av.autores_deinterlace = ConfigYesNo(default=False)
	config.av.autores_force_progressive = ConfigYesNo(default=False)
	config.av.manual_resolution_extmenu = ConfigYesNo(default=False)
	hertz = _("Hz")
	config.av.autores_sd = ConfigSelection(default="720p50", choices=[
		("720p50", f"720p50{hertz}"),
		("720p", "720p"),
		("1080i50", f"1080i50{hertz}"),
		("1080i", "1080i")
	])
	config.av.autores_480p24 = ConfigSelection(default="1080p24", choices=[
		("480p24", f"480p 24{hertz}"),
		("720p24", f"720p 24{hertz}"),
		("1080p24", f"1080p 24{hertz}")
	])
	config.av.autores_720p24 = ConfigSelection(default="720p24", choices=[
		("720p24", f"720p 24{hertz}"),
		("1080p24", f"1080p 24{hertz}"),
		("1080i50", f"1080i 50{hertz}"),
		("1080i", f"1080i 60{hertz}")
	])
	config.av.autores_1080p24 = ConfigSelection(default="1080p24", choices=[
		("1080p24", f"1080p 24{hertz}"),
		("1080p25", f"1080p 25{hertz}"),
		("1080i50", f"1080p 50{hertz}"),
		("1080i", f"1080i 60{hertz}")
	])
	config.av.autores_1080p25 = ConfigSelection(default="1080p25", choices=[
		("1080p25", f"1080p 25{hertz}"),
		("1080p50", f"1080p 50{hertz}"),
		("1080i50", f"1080i 50{hertz}")
	])
	config.av.autores_1080p30 = ConfigSelection(default="1080p30", choices=[
		("1080p30", f"1080p 30{hertz}"),
		("1080p", f"1080p 60{hertz}"),
		("1080i", f"1080i 60{hertz}")
	])
	config.av.autores_2160p24 = ConfigSelection(default="2160p24", choices=[
		("2160p24", f"2160p 24{hertz}"),
		("2160p25", f"2160p 25{hertz}"),
		("2160p30", f"2160p 30{hertz}")
	])
	config.av.autores_2160p25 = ConfigSelection(default="2160p25", choices=[
		("2160p25", f"2160p 25{hertz}"),
		("2160p50", f"2160p 50{hertz}")
	])
	config.av.autores_2160p30 = ConfigSelection(default="2160p30", choices=[
		("2160p30", f"2160p 30{hertz}"),
		("2160p", f"2160p 60{hertz}")
	])
	if AMLOGIC:
		config.av.policy_169 = ConfigSelection(default="11", choices=[
			("4", _("Stretch nonlinear")),
			("3", _("Stretch linear")),
			("1", _("Stretch full")),
			("10", _("Ignore")),
			("11", _("Letterbox")),
			("12", _("Pan&scan")),  # Should be "PanScan" or "Pan & Scan".
			("13", _("Combined")),
			("0", _("Pillarbox")),
		])
		config.av.policy_43 = ConfigSelection(default="8", choices=[
			("2", _("Pillarbox")),
			("6", _("Ignore")),
			("7", _("Letterbox")),
			("8", _("Pan&scan")),  # Should be "PanScan" or "Pan & Scan".
			("9", _("Combined")),
		])
	else:
		# Some boxes have a redundant proc entry for policy2 choices, but some don't (The choices are from a 16:9 point of view anyways)
		policy2ChoicesProc = "/proc/stb/video/policy2_choices"
		if not exists(policy2ChoicesProc):
			policy2ChoicesProc = "/proc/stb/video/policy_choices"
		policy2ChoicesRaw = fileReadLine(policy2ChoicesProc, default="letterbox", source=MODULE_NAME)
		choiceList = {}
		if "letterbox" in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Black bars on top/bottom in doubt, keep English term.
			choiceList.update({"letterbox": _("Letterbox")})
		if "panscan" in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Cropped content on left/right in doubt, keep English term.
			choiceList.update({"panscan": _("Pan&scan")})  # Should be "PanScan" or "Pan & Scan".
		if "nonliner" in policy2ChoicesRaw and "nonlinear" not in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching the top/bottom. Center of picture maintains aspect, top/bottom lose aspect heaver than on linear stretch.
			choiceList.update({"nonliner": _("Stretch nonlinear")})
		if "nonlinear" in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching the top/bottom. Center of picture maintains aspect, top/bottom lose aspect heaver than on linear stretch.
			choiceList.update({"nonlinear": _("Stretch nonlinear")})
		if "scale" in policy2ChoicesRaw and "auto" not in policy2ChoicesRaw and "bestfit" not in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (all parts lose aspect).
			choiceList.update({"scale": _("Stretch linear")})
		if "auto" in policy2ChoicesRaw and "bestfit" not in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (all parts lose aspect).
			choiceList.update({"auto": _("Stretch linear")})  # IanSav: This is duplicated!
		if "bestfit" in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (all parts lose aspect).
			choiceList.update({"bestfit": _("Stretch linear")})
		if "full" in policy2ChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (force aspect).
			choiceList.update({"full": _("Stretch full")})
		config.av.policy_169 = ConfigSelection(default="letterbox", choices=choiceList)
		policyChoicesRaw = fileReadLine("/proc/stb/video/policy_choices", default="panscan", source=MODULE_NAME)
		choiceList = {}
		if "pillarbox" in policyChoicesRaw and "panscan" not in policyChoicesRaw:
			# Very few boxes support "pillarbox" as an alias for "panscan" (Which in fact does pillarbox) so only add "pillarbox" if "panscan" is not listed in choices.
			#
			# TRANSLATORS: Aspect ratio policy: Black bars on left/right in doubt, keep English term.
			choiceList.update({"pillarbox": _("Pillarbox")})
		if "panscan" in policyChoicesRaw:
			# DRIVER BUG:	"panscan" in /proc actually does "pillarbox" (That's probably why an alias to it named "pillarbox" existed)!
			#		Interpret "panscan" setting with a "Pillarbox" text in order to show the correct value in GUI.
			#
			# TRANSLATORS: Aspect ratio policy: Black bars on left/right in doubt, keep English term.
			choiceList.update({"panscan": _("Pillarbox")})
		if "letterbox" in policyChoicesRaw:
			# DRIVER BUG:	"letterbox" in /proc actually does pan&scan.
			#		"letterbox" and 4:3 content on 16:9 TVs is mutually exclusive, as "letterbox" is the method to show wide content on narrow TVs.
			#		Probably the bug arose as the driver actually does the same here as it would for wide content on narrow TVs (it stretches the picture to fit width).
			#
			# TRANSLATORS: Aspect ratio policy: Fit width, cut/crop top and bottom (maintain aspect ratio).
			choiceList.update({"letterbox": _("Pan&scan")})  # Should be "PanScan" or "Pan & Scan".
		if "nonliner" in policyChoicesRaw and "nonlinear" not in policyChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching the left/right. Center 50% of picture maintain aspect, left/right 25% lose aspect heaver than on linear stretch.
			choiceList.update({"nonliner": _("Stretch nonlinear")})
		if "nonlinear" in policyChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching the left/right. Center 50% of picture maintain aspect, left/right 25% lose aspect heaver than on linear stretch.
			choiceList.update({"nonlinear": _("Stretch nonlinear")})
		# "auto", "bestfit" and "scale" are aliases for the same "Stretch linear".
		if "scale" in policyChoicesRaw and "auto" not in policyChoicesRaw and "bestfit" not in policyChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (all parts lose aspect).
			choiceList.update({"scale": _("Stretch linear")})
		if "auto" in policyChoicesRaw and "bestfit" not in policyChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (all parts lose aspect).
			choiceList.update({"auto": _("Stretch linear")})
		if "bestfit" in policyChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (all parts lose aspect).
			choiceList.update({"bestfit": _("Stretch linear")})
		if "full" in policyChoicesRaw:
			# TRANSLATORS: Aspect ratio policy: Display as fullscreen, with stretching all parts of the picture with the same factor (force aspect).
			choiceList.update({"full": _("Stretch full")})
		config.av.policy_43 = ConfigSelection(default="panscan", choices=choiceList)
	config.av.smart1080p = ConfigSelection(default="false", choices=[
		("false", _("Off")),
		("true", "1080p50: 24p/50p/60p"),
		("2160p50", "2160p50: 24p/50p/60p"),
		("1080i50", "1080i50: 24p/50i/60i"),
		("720p50", "720p50: 24p/50p/60p")
	])
	choiceList = [
		("cvbs", "CVBS"),
		("rgb", "RGB"),
		("svideo", "S-Video")
	]
	if config.av.yuvenabled.value:  # When YUV is not enabled, don't let the user select it.
		choiceList.append(("yuv", "YPbPr"))
	config.av.colorformat = ConfigSelection(default="rgb", choices=choiceList)
	config.av.aspectratio = ConfigSelection(default="16_9", choices=[
		("4_3_letterbox", _("4:3 Letterbox")),
		("4_3_panscan", _("4:3 PanScan")),
		("16_9", "16:9"),
		("16_9_always", _("16:9 Always")),
		("16_10_letterbox", _("16:10 Letterbox")),
		("16_10_panscan", _("16:10 PanScan")),
		("16_9_letterbox", _("16:9 Letterbox"))
	])
	config.av.aspect = ConfigSelection(default="16:9", choices=[
		("4:3", "4:3"),
		("16:9", "16:9"),
		("16:10", "16:10"),
		("auto", _("Automatic"))
	])
	config.av.tvsystem = ConfigSelection(default="pal", choices=[
		("pal", "PAL"),
		("ntsc", "NTSC"),
		("multinorm", _("Multi"))
	])
	config.av.wss = ConfigEnableDisable(default=True)
	config.av.generalAC3delay = ConfigSelectionNumber(-1000, 1000, 5, default=0)
	config.av.generalPCMdelay = ConfigSelectionNumber(-1000, 1000, 5, default=0)
	config.av.vcrswitch = ConfigEnableDisable(default=False)
	config.av.aspect.addNotifier(avSwitch.setAspect)
	config.av.wss.addNotifier(avSwitch.setWss)
	config.av.policy_43.addNotifier(avSwitch.setPolicy43)
	config.av.policy_169.addNotifier(avSwitch.setPolicy169)
	config.osd = ConfigSubsection()
	config.osd.language = ConfigText(default=config.misc.locale.value)
	config.osd.calibrationResolution = ConfigText(default="")
	if useOSDPositionAxis():
		limits = [int(x) for x in eAVControl.getInstance().getOSDAxis().split()]
		config.osd.dst_left = ConfigSelectionInteger(default=limits[0], first=limits[0] - 255, last=limits[0] + 255, step=1, wrap=False)
		config.osd.dst_top = ConfigSelectionInteger(default=limits[1], first=limits[1] - 255, last=limits[1] + 255, step=1, wrap=False)
		config.osd.dst_width = ConfigSelectionInteger(default=limits[2], first=limits[2] - 255, last=limits[2] + 255, step=1, wrap=False)
		config.osd.dst_height = ConfigSelectionInteger(default=limits[3], first=limits[3] - 255, last=limits[3] + 255, step=1, wrap=False)
	else:
		config.osd.dst_left = ConfigSelectionInteger(default=0, first=0, last=720, step=1, wrap=False)
		config.osd.dst_top = ConfigSelectionInteger(default=0, first=0, last=576, step=1, wrap=False)
		config.osd.dst_width = ConfigSelectionInteger(default=720, first=0, last=720, step=1, wrap=False)
		config.osd.dst_height = ConfigSelectionInteger(default=576, first=0, last=576, step=1, wrap=False)
	config.osd.alpha = ConfigSelectionInteger(default=255, first=0, last=255, step=1, wrap=False)
	config.osd.autoHide = ConfigYesNo(default=False)
	config.osd.autoHideDelay = ConfigSelectionInteger(default=30, first=10, last=300, step=10, wrap=False, units=_("seconds"))

	def setOSDAutoHide(configElement):
		eAVControl.getInstance().setOSDAutoHideTimeout(config.osd.autoHideDelay.value if config.osd.autoHide.value else 0)

	config.osd.autoHide.addNotifier(setOSDAutoHide)
	config.osd.autoHideDelay.addNotifier(setOSDAutoHide)

	def osdAutoHidePauseChanged(paused):
		from Screens.Toast import Toast  # Import after screen initialization to avoid circular imports.
		if Toast.instance:
			text = _("OSD auto-hide paused until the next GUI restart. Hold 0 to resume.") if paused else _("OSD auto-hide enabled.")
			Toast.instance.showToast(text, Toast.TYPE_INFO, 3)

	eAVControl.getInstance().osdAutoHidePauseChanged.get().append(osdAutoHidePauseChanged)
	config.osd.alpha_teletext = ConfigSelectionInteger(default=255, first=0, last=255, step=1, wrap=False)
	config.osd.alpha_webbrowser = ConfigSelectionInteger(default=255, first=0, last=255, step=1, wrap=False)
	config.osd.threeDmode = ConfigSelection(default="auto", choices=[
		("off", _("Off")),
		("auto", _("Auto")),
		("sidebyside", _("Side by Side")),
		("topandbottom", _("Top and Bottom"))
	])
	config.osd.threeDznorm = ConfigSlider(default=0, increment=1, limits=(-50, 50))
	config.osd.show3dextensions = ConfigYesNo(default=False)

	def setColorFormat(configElement):
		if config.av.videoport and config.av.videoport.value in ("YPbPr", "Scart-YPbPr"):
			avSwitch.setColorFormat("yuv")
		elif config.av.videoport and config.av.videoport.value in ("RCA"):
			avSwitch.setColorFormat("cvbs")
		else:
			avSwitch.setColorFormat(configElement.value)

	config.av.colorformat.addNotifier(setColorFormat)
	avSwitch.setInput("encoder")  # Initialize on startup.
	BoxInfo.setItem("ScartSwitch", eAVControl.getInstance().hasScartSwitch())
	bypassEDID = fileReadLine("/proc/stb/hdmi/bypass_edid_checking", default=None, source=MODULE_NAME)
	bypassEDID = bypassEDID.split() if bypassEDID else False
	BoxInfo.setItem("Canedidchecking", bypassEDID)
	if bypassEDID:
		def setEDIDBypass(configElement):
			value = "00000001" if configElement.value else "00000000"
			fileWriteLine("/proc/stb/hdmi/bypass_edid_checking", value, source=MODULE_NAME)

		config.av.bypass_edid_checking = ConfigYesNo(default=True)
		config.av.bypass_edid_checking.addNotifier(setEDIDBypass)
	else:
		config.av.bypass_edid_checking = ConfigNothing()
	colorspace = fileReadLine("/proc/stb/video/hdmi_colorspace", default=None, source=MODULE_NAME)
	colorspace = colorspace.split() if colorspace else AMLOGIC_SM1
	BoxInfo.setItem("havecolorspace", colorspace)
	if colorspace:
		def setHDMIColorspace(configElement):
			if AMLOGIC_SM1:
				eAVControl.getInstance().setHDMIColorspace(configElement.value)
			else:
				fileWriteLine("/proc/stb/video/hdmi_colorspace", configElement.value, source=MODULE_NAME)

		if MACHINEBUILD in ("vusolo4k", "vuuno4k", "vuuno4kse", "vuultimo4k", "vuduo4k", "vuduo4kse"):
			default = "Edid(Auto)"
			choiceList = [
				("Edid(Auto)", _("Auto")),
				("Hdmi_Rgb", "RGB"),
				("444", "YCbCr 444"),
				("422", "YCbCr 422"),
				("420", "YCbCr 420")
			]
		elif MACHINEBUILD in ("dm900", "dm920", "vuzero4k"):
			default = "Edid(Auto)"
			choiceList = [
				("Edid(Auto)", _("Auto")),
				("Hdmi_Rgb", "RGB"),
				("Itu_R_BT_709", "BT.709"),
				("DVI_Full_Range_RGB", _("Full Range RGB")),
				("FCC", "FCC 1953"),
				("Itu_R_BT_470_2_BG", "BT.470 BG"),
				("Smpte_170M", "SMPTE 170M"),
				("Smpte_240M", "SMPTE 240M"),
				("Itu_R_BT_2020_NCL", "BT.2020 NCL"),
				("Itu_R_BT_2020_CL", "BT.2020 CL"),
				("XvYCC_709", "BT.709 XvYCC"),
				("XvYCC_601", "BT.601 XvYCC")
			]
		else:
			default = "auto"
			choiceList = [
				("auto", _("Auto")),
				("rgb", "RGB"),
				("420", "YCbCr 420"),
				("422", "YCbCr 422"),
				("444", "YCbCr 444")
			]
		config.av.hdmicolorspace = ConfigSelection(default=default, choices=choiceList)
		config.av.hdmicolorspace.addNotifier(setHDMIColorspace)
	else:
		config.av.hdmicolorspace = ConfigNothing()
	colorimetry = fileReadLine("/proc/stb/video/hdmi_colorimetry", default=None, source=MODULE_NAME)
	colorimetry = colorimetry.split() if colorimetry else False
	BoxInfo.setItem("havecolorimetry", colorimetry)
	if colorimetry:
		def setHDMIColorimetry(configElement):
			sleep(0.1)
			fileWriteLine("/proc/stb/video/hdmi_colorimetry", configElement.value, source=MODULE_NAME)

		config.av.hdmicolorimetry = ConfigSelection(default="auto", choices=[
			("auto", _("Auto")),
			("bt2020ncl", "BT.2020 NCL"),
			("bt2020cl", "BT.2020 CL"),
			("bt709", "BT.709")
		])
		config.av.hdmicolorimetry.addNotifier(setHDMIColorimetry)
		config.av.hdmicolorimetry_hdr = ConfigSelection(default="auto", choices=[
			("auto", _("Auto")),
			("bt2020ncl", "BT.2020 NCL"),
			("bt2020cl", "BT.2020 CL")
		])
	else:
		config.av.hdmicolorimetry = ConfigNothing()
		config.av.hdmicolorimetry_hdr = ConfigNothing()
	boxMode = fileReadLine("/proc/stb/info/boxmode", default=None, source=MODULE_NAME)
	boxMode = boxMode.split() if boxMode else False
	BoxInfo.setItem("haveboxmode", boxMode)
	if boxMode:
		def setBoxMode(configElement):
			fileWriteLine("/proc/stb/info/boxmode", configElement.value, source=MODULE_NAME)

		config.av.boxmode = ConfigSelection(default="12", choices=[
			("12", _("PiP (no HDR)")),
			("1", _("12-bit HDR (no PiP)"))
		])
		config.av.boxmode.addNotifier(setBoxMode)
	else:
		config.av.boxmode = ConfigNothing()
	colorDepth = fileReadLine("/proc/stb/video/hdmi_colordepth", default=None, source=MODULE_NAME)
	colorDepth = colorDepth.split() if colorDepth else DREAM_AMLOGIC_SM1
	BoxInfo.setItem("havehdmicolordepth", colorDepth)
	if colorDepth:
		def setColorDepth(configElement):
			if DREAM_AMLOGIC_SM1:
				eAVControl.getInstance().setHDMIColordepth(configElement.value)
			else:
				fileWriteLine("/proc/stb/video/hdmi_colordepth", configElement.value, source=MODULE_NAME)

		config.av.hdmicolordepth = ConfigSelection(default="auto", choices=[
			("auto", _("Auto")),
			("8bit", _("8bit")),
			("10bit", _("10bit")),
			("12bit", _("12bit"))
		])
		config.av.hdmicolordepth.addNotifier(setColorDepth)
	else:
		config.av.hdmicolordepth = ConfigNothing()

	deinterlace = fileReadLine("/proc/stb/vmpeg/deinterlace", default=None, source=MODULE_NAME)
	BoxInfo.setItem("havedeinterlace", deinterlace is not None)
	if deinterlace is not None:
		def setDeinterlace(configElement):
			fileWriteLine("/proc/stb/vmpeg/deinterlace", configElement.value, source=MODULE_NAME)

		deinterlaceLabels = {
			"off": _("Off"),
			"auto": _("Auto"),
			"on": _("On"),
			"bob": "Bob"
		}
		deinterlaceChoices = fileReadLine("/proc/stb/vmpeg/deinterlace_choices", default=None, source=MODULE_NAME)
		deinterlaceChoices = deinterlaceChoices.split() if deinterlaceChoices else list(deinterlaceLabels)
		config.av.deinterlace = ConfigSelection(default="auto" if "auto" in deinterlaceChoices else deinterlaceChoices[0], choices=[
			(value, deinterlaceLabels.get(value, value)) for value in deinterlaceChoices
		])
		config.av.deinterlace.addNotifier(setDeinterlace)
	else:
		config.av.deinterlace = ConfigNothing()

	syncMode = fileReadLine("/proc/stb/video/sync_mode_choices", default=None, source=MODULE_NAME)
	syncMode = syncMode.split() if syncMode else False
	BoxInfo.setItem("havesyncmode", syncMode)
	if syncMode:
		def setSyncMode(configElement):
			fileWriteLine("/proc/stb/video/sync_mode", configElement.value, source=MODULE_NAME)

		config.av.sync_mode = ConfigSelection(default="slow", choices=[
			("slow", _("Slow motion")),
			("hold", _("Hold first frame")),
			("black", _("Black screen")),
		])
		config.av.sync_mode.addNotifier(setSyncMode)
	else:
		config.av.sync_mode = ConfigNothing()
	# In the driver of AmlogicSM1 (linux-gtx) this file takes test commands: "hlg..." and "hdr..." are sent to the TV at once, whatever is on. It follows the picture by itself.
	AMLHDRSupport = exists("/sys/class/amhdmitx/amhdmitx0/config") and not AMLOGIC_SM1
	BoxInfo.setItem("haveamlhdrsupport", AMLHDRSupport)
	if AMLHDRSupport:
		def setAMLHDR10(configElement):
			fileWriteLine("/sys/class/amhdmitx/amhdmitx0/config", configElement.value, source=MODULE_NAME)

		def setAMLHLG(configElement):
			fileWriteLine("/sys/class/amhdmitx/amhdmitx0/config", configElement.value, source=MODULE_NAME)

		config.av.amlhdr10_support = ConfigSelection(default="hdr10-2", choices=[
			("hdr10-1", _("Force enabled")),
			("hdr10-0", _("Force disabled")),
			("hdr10-2", _("Controlled by HDMI"))
		])
		config.av.amlhdr10_support.addNotifier(setAMLHDR10)
		config.av.amlhlg_support = ConfigSelection(default="hlg-2", choices=[
			("hlg-1", _("Force enabled")),
			("hlg-0", _("Force disabled")),
			("hlg-2", _("Controlled by HDMI"))
		])
		config.av.amlhlg_support.addNotifier(setAMLHLG)
	else:
		config.av.amlhdr10_support = ConfigNothing()
		config.av.amlhlg_support = ConfigNothing()
	hdrType = fileReadLine("/proc/stb/video/hdmi_hdrtype", default=None, source=MODULE_NAME)
	hdrType = hdrType.split() if hdrType else False
	BoxInfo.setItem("havehdmihdrtype", hdrType)
	if hdrType:
		def setHDRType(configElement):
			fileWriteLine("/proc/stb/video/hdmi_hdrtype", configElement.value, source=MODULE_NAME)

		hdrTypeLabels = {
			"auto": _("Auto"),
			"dolby": "Dolby Vision",
			"none": "SDR",
			"hdr10": "HDR10",
			"hdr10+": "HDR10+",
			"hlg": "HLG"
		}
		hdrTypeChoices = fileReadLine("/proc/stb/video/hdmi_hdrtype_choices", default=None, source=MODULE_NAME)
		hdrTypeChoices = hdrTypeChoices.split() if hdrTypeChoices else ["auto", "dolby", "none", "hdr10", "hlg"]
		config.av.hdmihdrtype = ConfigSelection(default="auto" if "auto" in hdrTypeChoices else hdrTypeChoices[0], choices=[
			(value, hdrTypeLabels.get(value, value.upper())) for value in hdrTypeChoices
		])
		config.av.hdmihdrtype.addNotifier(setHDRType)
		config.av.hdmihdrtype_switch = ConfigYesNo(default=False)
	else:
		config.av.hdmihdrtype = ConfigNothing()
		config.av.hdmihdrtype_switch = ConfigNothing()
	hdrOsd = fileReadLine("/proc/stb/video/hdmi_hdr_osd", default=None, source=MODULE_NAME)
	BoxInfo.setItem("havehdmihdrosd", bool(hdrOsd))
	if hdrOsd:
		def setHDMIHdrOsd(configElement):
			fileWriteLine("/proc/stb/video/hdmi_hdr_osd", configElement.value, source=MODULE_NAME)

		hdrOsdChoices = [
			("32767 0 -16384", _("GigaBlue optimized")),
			("0 0 0", _("Broadcom default"))
		]
		config.av.hdmihdrosd = ConfigSelection(default=hdrOsd if hdrOsd in dict(hdrOsdChoices) else "32767 0 -16384", choices=hdrOsdChoices)
		config.av.hdmihdrosd.addNotifier(setHDMIHdrOsd)
	else:
		config.av.hdmihdrosd = ConfigNothing()
	hdrSupport = fileReadLine("/proc/stb/hdmi/hlg_support_choices", default=None, source=MODULE_NAME)
	hdrSupport = hdrSupport.split() if hdrSupport else False
	BoxInfo.setItem("HDRSupport", hdrSupport)
	if hdrSupport:
		def setHlgSupport(configElement):
			fileWriteLine("/proc/stb/hdmi/hlg_support", configElement.value, source=MODULE_NAME)

		def setHdr10Support(configElement):
			fileWriteLine("/proc/stb/hdmi/hdr10_support", configElement.value, source=MODULE_NAME)

		def setDisable12Bit(configElement):
			fileWriteLine("/proc/stb/video/disable_12bit", "1" if configElement.value else "0", source=MODULE_NAME)

		def setDisable10Bit(configElement):
			fileWriteLine("/proc/stb/video/disable_10bit", "1" if configElement.value else "0", source=MODULE_NAME)

		config.av.hlg_support = ConfigSelection(default="auto(EDID)", choices=[
			("auto(EDID)", _("Controlled by HDMI")),
			("yes", _("Force enabled")),
			("no", _("Force disabled"))
		])
		config.av.hlg_support.addNotifier(setHlgSupport)
		config.av.hdr10_support = ConfigSelection(default="auto(EDID)", choices=[
			("auto(EDID)", _("Controlled by HDMI")),
			("yes", _("Force enabled")),
			("no", _("Force disabled"))
		])
		config.av.hdr10_support.addNotifier(setHdr10Support)
		config.av.allow_12bit = ConfigYesNo(default=False)
		config.av.allow_12bit.addNotifier(setDisable12Bit)
		config.av.allow_10bit = ConfigYesNo(default=False)
		config.av.allow_10bit.addNotifier(setDisable10Bit)
	audioSource = fileReadLine("/sys/devices/virtual/amhdmitx/amhdmitx0/audio_source" if AMLOGIC else "/proc/stb/hdmi/audio_source", default=None, source=MODULE_NAME)
	audioSource = audioSource.split() if audioSource else False
	BoxInfo.setItem("Canaudiosource", audioSource)
	if audioSource:
		def setAudioSource(configElement):
			fileWriteLine("/sys/devices/virtual/amhdmitx/amhdmitx0/audio_source" if AMLOGIC else "/proc/stb/hdmi/audio_source", configElement.value, source=MODULE_NAME)

		if AMLOGIC:
			config.av.audio_source = ConfigSelection(default="0", choices=[
				("0", "PCM"),
				("1", "S/PDIF"),
				("2", _("Bluetooth"))
			])
		else:
			# the driver lists its sources; the WeTek Play2 adds bluetooth
			names = {"pcm": "PCM", "spdif": "S/PDIF", "bluetooth": _("Bluetooth")}
			sources = fileReadLine("/proc/stb/hdmi/audio_source_choices", default="pcm spdif", source=MODULE_NAME).split()
			config.av.audio_source = ConfigSelection(default="pcm", choices=[(x, names.get(x, x)) for x in sources])
		config.av.audio_source.addNotifier(setAudioSource)
	else:
		config.av.audio_source = ConfigNothing()
	surround = fileReadLine("/proc/stb/audio/3d_surround_choices", default=None, source=MODULE_NAME)
	surround = surround.split() if surround else False
	BoxInfo.setItem("Can3DSurround", surround)
	if surround:
		def set3DSurround(configElement):
			fileWriteLine("/proc/stb/audio/3d_surround", configElement.value, source=MODULE_NAME)

		config.av.surround_3d = ConfigSelection(default="none", choices=[
			("none", _("Off")),
			("hdmi", "HDMI"),
			("spdif", "S/PDIF"),
			("dac", "DAC")
		])
		config.av.surround_3d.addNotifier(set3DSurround)
	else:
		config.av.surround_3d = ConfigNothing()
	surroundSpeaker = fileReadLine("/proc/stb/audio/3d_surround_speaker_position_choices", default=None, source=MODULE_NAME)
	surroundSpeaker = surroundSpeaker.split() if surroundSpeaker else False
	BoxInfo.setItem("Can3DSpeaker", surroundSpeaker)
	if surroundSpeaker:
		def set3DSurroundSpeaker(configElement):
			fileWriteLine("/proc/stb/audio/3d_surround_speaker_position", configElement.value, source=MODULE_NAME)

		config.av.surround_3d_speaker = ConfigSelection(default="center", choices=[
			("center", _("Center")),
			("wide", _("Wide")),
			("extrawide", _("Extra wide"))
		])
		config.av.surround_3d_speaker.addNotifier(set3DSurroundSpeaker)
	else:
		config.av.surround_3d_speaker = ConfigNothing()
	autoVolume = fileReadLine("/proc/stb/audio/avl_choices", default=None, source=MODULE_NAME)
	autoVolume = autoVolume.split() if autoVolume else False
	BoxInfo.setItem("CanAutoVolume", autoVolume)
	if autoVolume:
		def setAutoVolume(configElement):
			fileWriteLine("/proc/stb/audio/avl", configElement.value, source=MODULE_NAME)

		config.av.autovolume = ConfigSelection(default="none", choices=[
			("none", _("Off")),
			("hdmi", "HDMI"),
			("spdif", "S/PDIF"),
			("dac", "DAC")
		])
		config.av.autovolume.addNotifier(setAutoVolume)
	else:
		config.av.autovolume = ConfigNothing()
	def setAudioMode(mode, value):
		path = join("/var/run", f"gtx-audio-{mode}") if AMLOGIC_SM1 else join("/proc/stb/audio", mode)
		fileWriteLine(path, value, source=MODULE_NAME)

	if AMLOGIC_SM1:
		def setHdmiAudioEnabled(configElement):
			eAVControl.getInstance().setHdmiAudioEnabled(configElement.value)

		BoxInfo.setItem("CanSwitchHdmiAudio", True)
		config.av.hdmiAudioEnabled = ConfigYesNo(default=True)
		config.av.hdmiAudioEnabled.addNotifier(setHdmiAudioEnabled)

	multiChannel = access("/proc/stb/audio/multichannel_pcm", W_OK)
	BoxInfo.setItem("supportPcmMultichannel", multiChannel)
	if multiChannel:
		def setPCMMultichannel(configElement):
			fileWriteLine("/proc/stb/audio/multichannel_pcm", configElement.value and "enable" or "disable", source=MODULE_NAME)

		config.av.pcm_multichannel = ConfigYesNo(default=False)
		config.av.pcm_multichannel.addNotifier(setPCMMultichannel)

	if AMLOGIC:
		downmixAC3 = True
		BoxInfo.setItem("CanPcmMultichannel", True)
	else:
		downmixAC3 = fileReadLine("/proc/stb/audio/ac3_choices", default=None, source=MODULE_NAME)
		if downmixAC3:
			downmixAC3 = "downmix" in downmixAC3
		else:
			downmixAC3 = False
			BoxInfo.setItem("CanPcmMultichannel", False)
	BoxInfo.setItem("CanDownmixAC3", downmixAC3)
	if downmixAC3:
		def setAC3Downmix(configElement):
			if AMLOGIC_SM1:
				setAudioMode("ac3", "downmix" if configElement.value else "passthrough")
			elif AMLOGIC:
				fileWriteLine("/sys/class/audiodsp/digital_raw", configElement.value, source=MODULE_NAME)
			else:
				value = configElement.value and "downmix" or "passthrough"
				if MACHINEBUILD in ("dm900", "dm920", "dm7080", "dm820", "dm520"):
					value = configElement.value
				fileWriteLine("/proc/stb/audio/ac3", value, source=MODULE_NAME)

			if BoxInfo.getItem("supportPcmMultichannel", False) and not configElement.value:
				BoxInfo.setItem("CanPcmMultichannel", True)
			else:
				BoxInfo.setItem("CanPcmMultichannel", False)
				if multiChannel:
					config.av.pcm_multichannel.setValue(False)

		if MACHINEBUILD in ("dm900", "dm920", "dm7080", "dm820", "dm520"):
			config.av.downmix_ac3 = ConfigSelection(default="downmix", choices=[
				("downmix", _("Downmix")),
				("passthrough", _("Pass-through")),
				("multichannel", _("Convert to multi-channel PCM")),
				("hdmi_best", _("Use best / Controlled by HDMI"))
			])
		elif BoxInfo.getItem("DreamOneTwo"):
			config.av.downmix_ac3 = ConfigSelection(default="0", choices=[
				("0", _("Downmix")),
				("1", _("Pass-through")),
				("2", _("Use best / Controlled by HDMI"))
			])
		else:
			config.av.downmix_ac3 = ConfigYesNo(default=True)
		config.av.downmix_ac3.addNotifier(setAC3Downmix)
	else:
		config.av.downmix_ac3 = ConfigNothing()
	AC3plusTranscode = fileReadLine("/proc/stb/audio/ac3plus_choices", default=None, source=MODULE_NAME)
	AC3plusTranscode = AC3plusTranscode.split() if AC3plusTranscode else False
	if not AC3plusTranscode and DREAM_AMLOGIC_SM1:
		AC3plusTranscode = ["downmix", "passthrough", "hdmi_best", "force_ac3"]
	BoxInfo.setItem("CanAC3plusTranscode", AC3plusTranscode)
	if AC3plusTranscode:
		def setAC3plusTranscode(configElement):
			setAudioMode("ac3plus", configElement.value)

		if MACHINEBUILD in ("dm900", "dm920", "dm7080", "dm820", "dm520"):
			choiceList = [
					("use_hdmi_caps", _("Controlled by HDMI")),
					("force_ac3", _("Convert to AC3")),
					("multichannel", _("Convert to multi-channel PCM")),
					("hdmi_best", _("Use best / Controlled by HDMI")),
					("force_ddp", _("Force AC3plus"))
				]
		elif MACHINEBUILD in ("gbquad4k", "gbquad4kpro", "gbue4k", "gbx34k", "vuduo4klite"):
			choiceList = [
					("downmix", _("Downmix")),
					("passthrough", _("Pass-through")),
					("force_ac3", _("Convert to AC3")),
					("multichannel", _("Convert to multi-channel PCM")),
					("force_dts", _("Convert to DTS"))
				]
		elif DREAM_AMLOGIC_SM1:
			choiceList = [
					("hdmi_best", _("Use best / Controlled by HDMI")),
					("passthrough", _("Pass-through")),
					("downmix", _("Downmix")),
					("force_ac3", _("Convert to AC3"))
				]
		else:
			choiceList = [
					("use_hdmi_caps", _("Controlled by HDMI")),
					("force_ac3", _("Convert to AC3"))
				]
		choiceList = [x for x in choiceList if x[0] in AC3plusTranscode] or choiceList  # Only offer modes the driver reports.
		default = "force_ac3" if "force_ac3" in [x[0] for x in choiceList] else choiceList[0][0]
		config.av.transcodeac3plus = ConfigSelection(default=default, choices=choiceList)
		config.av.transcodeac3plus.addNotifier(setAC3plusTranscode)
	AC4 = DREAM_AMLOGIC_SM1
	BoxInfo.setItem("CanAC4", AC4)
	if AC4:
		def setAC4(configElement):
			setAudioMode("ac4", configElement.value)

		config.av.ac4 = ConfigSelection(default="hdmi_best", choices=[
			("hdmi_best", _("Use best / Controlled by HDMI")),
			("passthrough", _("Pass-through")),
			("downmix", _("Downmix"))
		])
		config.av.ac4.addNotifier(setAC4)
	else:
		config.av.ac4 = ConfigNothing()
	dtsHD = fileReadLine("/proc/stb/audio/dtshd_choices", default=None, source=MODULE_NAME)
	dtsHD = dtsHD.split() if dtsHD else False
	if not dtsHD and DREAM_AMLOGIC_SM1:
		dtsHD = ["downmix", "passthrough", "hdmi_best"]
	if AMLOGIC_SM1 and "dts_core" not in dtsHD:
		dtsHD.append("dts_core")
	BoxInfo.setItem("CanDTSHD", dtsHD)
	if dtsHD:
		def setDTSHD(configElement):
			setAudioMode("dtshd", configElement.value)

		if MACHINEBUILD in ("dm7080", "dm820"):
			default = "use_hdmi_caps"
			choiceList = [
				("use_hdmi_caps", _("Controlled by HDMI")),
				("force_dts", _("Convert to DTS"))
			]
		elif DREAM_AMLOGIC_SM1:
			default = "downmix"
			choiceList = [
				("hdmi_best", _("Use best / Controlled by HDMI")),
				("passthrough", _("Pass-through")),
				("downmix", _("Downmix"))
			]
		else:
			default = "downmix"
			choiceList = [
				("downmix", _("Downmix")),
				("passthrough", _("Pass-through")),
				("force_dts", _("Convert to DTS")),
				("use_hdmi_caps", _("Controlled by HDMI")),
				("multichannel", _("Convert to multi-channel PCM")),
				("hdmi_best", _("Use best / Controlled by HDMI"))
			]
		if AMLOGIC_SM1:
			choiceList.insert(2, ("dts_core", _("DTS Digital Surround (DTS Core)")))
		choiceList = [x for x in choiceList if x[0] in dtsHD] or choiceList  # Only offer modes the driver reports.
		if default not in [x[0] for x in choiceList]:
			default = choiceList[0][0]
		config.av.dtshd = ConfigSelection(default=default, choices=choiceList)
		config.av.dtshd.addNotifier(setDTSHD)
	if DREAM_AMLOGIC_SM1:
		def setTrueHD(configElement):
			setAudioMode("truehd", configElement.value)

		BoxInfo.setItem("CanTrueHD", ["downmix", "passthrough", "hdmi_best"])
		config.av.truehd = ConfigSelection(default="downmix", choices=[
			("hdmi_best", _("Use best / Controlled by HDMI")),
			("passthrough", _("Pass-through")),
			("downmix", _("Downmix"))
		])
		config.av.truehd.addNotifier(setTrueHD)
	else:
		BoxInfo.setItem("CanTrueHD", False)
	wmaPro = fileReadLine("/proc/stb/audio/wmapro_choices", default=None, source=MODULE_NAME)
	wmaPro = wmaPro.split() if wmaPro else False
	BoxInfo.setItem("CanWMAPRO", wmaPro)
	if wmaPro:
		def setWMAPro(configElement):
			fileWriteLine("/proc/stb/audio/wmapro", configElement.value, source=MODULE_NAME)

		config.av.wmapro = ConfigSelection(default="downmix", choices=[
			("downmix", _("Downmix")),
			("passthrough", _("Pass-through")),
			("multichannel", _("Convert to multi-channel PCM")),
			("hdmi_best", _("Use best / Controlled by HDMI"))
		])
		config.av.wmapro.addNotifier(setWMAPro)
	dtsDownmix = fileReadLine("/proc/stb/audio/dts_choices", default=None, source=MODULE_NAME)
	dtsDownmix = "downmix" in dtsDownmix if dtsDownmix else False
	BoxInfo.setItem("CanDownmixDTS", dtsDownmix)
	if dtsDownmix:
		def setDTSDownmix(configElement):
			fileWriteLine("/proc/stb/audio/dts", configElement.value and "downmix" or "passthrough", source=MODULE_NAME)

		config.av.downmix_dts = ConfigYesNo(default=True)
		config.av.downmix_dts.addNotifier(setDTSDownmix)
	aacDownmix = fileReadLine("/proc/stb/audio/aac_choices", default=None, source=MODULE_NAME)
	aacDownmix = "downmix" in aacDownmix if aacDownmix else False
	BoxInfo.setItem("CanDownmixAAC", aacDownmix)
	if aacDownmix:
		def setAACDownmix(configElement):
			value = configElement.value if MACHINEBUILD in ("dm900", "dm920", "dm7080", "dm820", "dm520", "gbquad4k", "gbquad4kpro", "gbue4k", "gbx34k", "vuduo4klite") else configElement.value and "downmix" or "passthrough"
			fileWriteLine("/proc/stb/audio/aac", value, source=MODULE_NAME)

		if MACHINEBUILD in ("dm900", "dm920", "dm7080", "dm820", "dm520"):
			config.av.downmix_aac = ConfigSelection(default="downmix", choices=[
				("downmix", _("Downmix")),
				("passthrough", _("Pass-through")),
				("multichannel", _("Convert to multi-channel PCM")),
				("hdmi_best", _("Use best / Controlled by HDMI"))
			])
		elif MACHINEBUILD in ("gbquad4k", "gbquad4kpro", "gbue4k", "gbx34k", "vuduo4klite"):
			config.av.downmix_aac = ConfigSelection(default="downmix", choices=[
				("downmix", _("Downmix")),
				("passthrough", _("Pass-through")),
				("multichannel", _("Convert to multi-channel PCM")),
				("force_ac3", _("Convert to AC3")),
				("force_dts", _("Convert to DTS")),
				("use_hdmi_caps", _("Use best / Controlled by HDMI"))
			])
		else:
			config.av.downmix_aac = ConfigYesNo(default=True)
		config.av.downmix_aac.addNotifier(setAACDownmix)
	aacplusDownmix = fileReadLine("/proc/stb/audio/aacplus_choices", default=None, source=MODULE_NAME)
	aacplusDownmix = "downmix" in aacplusDownmix if aacplusDownmix else False
	BoxInfo.setItem("CanDownmixAACPlus", aacplusDownmix)
	if aacplusDownmix:
		def setAACDownmixPlus(configElement):
			fileWriteLine("/proc/stb/audio/aacplus", configElement.value, source=MODULE_NAME)

		config.av.downmix_aacplus = ConfigSelection(default="downmix", choices=[
			("downmix", _("Downmix")),
			("passthrough", _("Pass-through")),
			("multichannel", _("Convert to multi-channel PCM")),
			("force_ac3", _("Convert to AC3")),
			("force_dts", _("Convert to DTS"))
		])
		config.av.downmix_aacplus.addNotifier(setAACDownmixPlus)
	if exists("/proc/stb/audio/aac_transcode_choices"):
		aacTranscodeAll = [
			("off", _("Off")),
			("ac3", "AC3"),
			("dts", "DTS"),
			("force_ac3", _("Convert to AC3"))
		]
		# The translation text must look exactly like the read value. It is then adjusted with the PO file.
		aactranscodeChoices = fileReadLine("/proc/stb/audio/aac_transcode_choices", default=None, source=MODULE_NAME)
		aactranscodeChoices = aactranscodeChoices.split() if aactranscodeChoices else []
		aacTranscode = [(x[0], x[1]) for x in aacTranscodeAll if x[0] in aactranscodeChoices]
		default = aacTranscode[0][0] if aacTranscode else "off"
		print(f"[AVSwitch] aactranscodeChoices choices={aactranscodeChoices}, default={default}.")
	else:
		aacTranscode = False
	if not aacTranscode and DREAM_AMLOGIC_SM1:
		aacTranscode = [("off", _("Off")), ("force_ac3", _("Convert to AC3"))]
		default = "off"
	BoxInfo.setItem("CanAACTranscode", aacTranscode)
	if aacTranscode:
		def setAACTranscode(configElement):
			setAudioMode("aac_transcode", configElement.value)

		config.av.transcodeaac = ConfigSelection(default=default, choices=aacTranscode)
		config.av.transcodeaac.addNotifier(setAACTranscode)
	else:
		config.av.transcodeaac = ConfigNothing()
	btAudio = fileReadLine("/proc/stb/audio/btaudio", default=None, source=MODULE_NAME)
	btAudio = btAudio.split() if btAudio else False
	BoxInfo.setItem("CanBTAudio", btAudio)
	if btAudio:
		def setBTAudio(configElement):
			fileWriteLine("/proc/stb/audio/btaudio", "on" if configElement.value else "off", source=MODULE_NAME)

		config.av.btaudio = ConfigOnOff(default=False)
		config.av.btaudio.addNotifier(setBTAudio)
	else:
		config.av.btaudio = ConfigNothing()
	btAudioDelay = fileReadLine("/proc/stb/audio/btaudio_delay", default=None, source=MODULE_NAME)
	btAudioDelay = btAudioDelay.split() if btAudioDelay else False
	BoxInfo.setItem("CanBTAudioDelay", btAudioDelay)
	if btAudioDelay:
		def setBTAudioDelay(configElement):
			fileWriteLine("/proc/stb/audio/btaudio_delay", format(configElement.value * 90, "x"), source=MODULE_NAME)

		config.av.btaudiodelay = ConfigSelectionNumber(min=-1000, max=1000, stepwidth=5, default=0)
		config.av.btaudiodelay.addNotifier(setBTAudioDelay)
	else:
		config.av.btaudiodelay = ConfigNothing()
	if exists("/proc/stb/vmpeg/0/pep_scaler_sharpness"):
		def setScalerSharpness(configElement):
			error = False
			if not fileWriteLine("/proc/stb/vmpeg/0/pep_scaler_sharpness", f"{configElement.value:08X}\n", source=MODULE_NAME):
				error = True
			if not error and not fileWriteLine("/proc/stb/vmpeg/0/pep_apply", "1", source=MODULE_NAME):
				error = True
			if error:
				print(f"[AVSwitch] Setting scaler sharpness to '{configElement.value:08X}' failed!")
			else:
				print(f"[AVSwitch] Setting scaler sharpness to '{configElement.value:08X}'.")

		default = 5 if MACHINEBUILD in ("gbquad", "gbquadplus") else 13
		config.av.scaler_sharpness = ConfigSlider(default=default, limits=(0, 26))
		config.av.scaler_sharpness.addNotifier(setScalerSharpness)
	else:
		config.av.scaler_sharpness = NoSave(ConfigNothing())
	avSwitch.setConfiguredMode()


class AVSwitchBase:
	axis = {
		"480i": "0 0 719 479",
		"480p": "0 0 719 479",
		"576i": "0 0 719 575",
		"576p": "0 0 719 575",
		"720p": "0 0 1279 719",
		"1080i": "0 0 1919 1079",
		"1080p": "0 0 1919 1079",
		"2160p30": "0 0 3839 2159",
		"2160p": "0 0 3839 2159",
		"smpte": "0 0 4095 2159"
	}
	rates = {}  # High-level, use selectable modes.
	rates["PAL"] = {
		"50Hz": {50: "pal"},
		"60Hz": {60: "pal60"},
		"multi": {50: "pal", 60: "pal60"}
	}
	rates["NTSC"] = {
		"60Hz": {60: "ntsc"}
	}
	rates["Multi"] = {
		"multi": {50: "pal", 60: "ntsc"}
	}
	rates["480i"] = {"60Hz": {60: "480i"}}
	rates["576i"] = {"50Hz": {50: "576i"}}
	rates["480p"] = {"60Hz": {60: "480p"}}
	rates["576p"] = {"50Hz": {50: "576p"}}
	rates["720p"] = {
		"50Hz": {50: "720p50"},
		"60Hz": {60: "720p"},
		"multi": {50: "720p50", 60: "720p"},
		"auto": {50: "720p50", 60: "720p", 24: "720p24"}
	}
	rates["1080i"] = {
		"50Hz": {50: "1080i50"},
		"60Hz": {60: "1080i"},
		"multi": {50: "1080i50", 60: "1080i"},
		"auto": {50: "1080i50", 60: "1080i", 24: "1080i24"}
	}
	rates["1080p"] = {
		"50Hz": {50: "1080p50"},
		"60Hz": {60: "1080p"},
		"30Hz": {30: "1080p30"},
		"25Hz": {25: "1080p25"},
		"24Hz": {24: "1080p24"},
		"multi": {50: "1080p50", 60: "1080p"},
		"auto": {50: "1080p50", 60: "1080p", 24: "1080p24"}
	}
	rates["2160p"] = {
		"50Hz": {50: "2160p50"},
		"60Hz": {60: "2160p"},
		"30Hz": {30: "2160p30"},
		"25Hz": {25: "2160p25"},
		"24Hz": {24: "2160p24"},
		"multi": {50: "2160p50", 60: "2160p"},
		"auto": {50: "2160p50", 60: "2160p", 24: "2160p24"}
	}
	rates["2160p30"] = {
		"25Hz": {50: "2160p25"},
		"30Hz": {60: "2160p30"},
		"multi": {50: "2160p25", 60: "2160p30"},
		"auto": {50: "2160p25", 60: "2160p30", 24: "2160p24"}
	}
	rates["smpte"] = {
		"50Hz": {50: "smpte50"},
		"60Hz": {60: "smpte60"},
		"30Hz": {30: "smpte30"},
		"25Hz": {25: "smpte25"},
		"24Hz": {24: "smpte24"},
		"auto": {60: "smpte60"}
	}
	rates["PC"] = {
		"1024x768": {60: "1024x768"},
		"800x600": {60: "800x600"},  # also not possible
		"720x480": {60: "720x480"},
		"720x576": {60: "720x576"},
		"1280x720": {60: "1280x720"},
		"1280x720 multi": {50: "1280x720_50", 60: "1280x720"},
		"1920x1080": {60: "1920x1080"},
		"1920x1080 multi": {50: "1920x1080", 60: "1920x1080_50"},
		"1280x1024": {60: "1280x1024"},
		"1366x768": {60: "1366x768"},
		"1366x768 multi": {50: "1366x768", 60: "1366x768_50"},
		"1280x768": {60: "1280x768"},
		"640x480": {60: "640x480"}
	}
	modes = {}  # A list of (high-level) modes for a certain port.
	modes["Scart"] = [
		"PAL",
		"NTSC",
		"Multi"
	]
	modes["HDMI"] = ["720p", "1080p", "smpte", "2160p30", "2160p", "1080i", "576p", "576i", "480p", "480i"]
	modes["YPbPr"] = modes["HDMI"]
	if BoxInfo.getItem("scartyuv", False):
		modes["Scart-YPbPr"] = modes["HDMI"]
	if "YPbPr" in modes and not BoxInfo.getItem("yuv", False):
		del modes["YPbPr"]
	if "Scart" in modes and not BoxInfo.getItem("scart", False) and not BoxInfo.getItem("rca", False) and not BoxInfo.getItem("avjack", False):
		del modes["Scart"]
	if MACHINEBUILD == "mutant2400":
		mode = fileReadLine("/proc/stb/info/board_revision", default="", source=MODULE_NAME)
		if mode >= "2":
			del modes["YPbPr"]
	widescreenModes = tuple([x for x in modes["HDMI"] if x not in ("576p", "576i", "480p", "480i")])
	letterbox = _("Letterbox")
	ASPECT_SWITCH_MSG = (_("16:9 reset to normal"),
		f"1.85:1 {letterbox}",
		f"2.00:1 {letterbox}",
		f"2.21:1 {letterbox}",
		f"2.35:1 {letterbox}"
	)

	def __init__(self):
		self.last_modes_preferred = []
		self.on_hotplug = CList()
		self.current_mode = None
		self.current_port = None
		print(f"[AVSwitch] getAvailableModes: '{eAVControl.getInstance().getAvailableModes()}'.")
		self.is24hzAvailable()
		self.readPreferredModes()
		self.createConfig()

	def readAvailableModes(self):
		modes = eAVControl.getInstance().getAvailableModes()
		return modes.split()

	def is24hzAvailable(self):
		BoxInfo.setItem("have24hz", eAVControl.getInstance().has24hz())

	def readPreferredModes(self, saveMode=False, readOnly=False):
		modes = ""
		if config.av.edid_override.value is False:
			modes = eAVControl.getInstance().getPreferredModes(1)
			if saveMode:
				modes = modes.split()
				return modes if len(modes) > 1 else []

			print(f"[AVSwitch] getPreferredModes: '{modes}'.")
			seen = set()
			self.modes_preferred = [m for m in modes.split() if 'x' not in m and not (m in seen or seen.add(m))]  # Remove duplicates and modes with 'x' in the name, which are not real modes.
		if len(modes) < 2:
			self.modes_preferred = self.readAvailableModes()
			print(f"[AVSwitch] Used default modes: {self.modes_preferred}.")
		if len(self.modes_preferred) <= 2:
			print(f"[AVSwitch] Preferend modes not okay, possible driver failer, length={len(self.modes_preferred)}.")
			self.modes_preferred = self.readAvailableModes()
		if readOnly:
			return self.modes_preferred
		if self.modes_preferred != self.last_modes_preferred:
			self.last_modes_preferred = self.modes_preferred
			self.on_hotplug("HDMI")  # must be HDMI

	def getWindowsAxis(self):
		port = getattr(config.av.videoport, "value", None)
		mode = None
		if port and port in config.av.videomode:
			mode = config.av.videomode[port].value
		elif "HDMI" in config.av.videomode:
			port = "HDMI"
			mode = config.av.videomode[port].value
		else:
			for fallbackPort in config.av.videomode.keys():
				port = fallbackPort
				mode = config.av.videomode[fallbackPort].value
				break

		if eAVControl.getInstance().hasVideoAxis():
			return eAVControl.getInstance().getVideoAxis(mode or "720p")

		if mode not in self.axis:
			print(f"[AVSwitch] getWindowsAxis: Missing port/mode mapping for port='{port}', mode='{mode}', fallback to 720p.")
			mode = "720p"

		return self.axis.get(mode, self.axis["720p"])

	def createConfig(self, *args):
		config.av.videomode = ConfigSubDict()
		config.av.autores_mode_sd = ConfigSubDict()
		config.av.autores_mode_hd = ConfigSubDict()
		config.av.autores_mode_fhd = ConfigSubDict()
		config.av.autores_mode_uhd = ConfigSubDict()
		config.av.videorate = ConfigSubDict()
		config.av.autores_rate_sd = ConfigSubDict()
		config.av.autores_rate_hd = ConfigSubDict()
		config.av.autores_rate_fhd = ConfigSubDict()
		config.av.autores_rate_uhd = ConfigSubDict()
		portList = []  # Create list of output ports.
		for port in self.getPortList():
			if "HDMI" in port:
				portList.insert(0, (port, port))
			else:
				portList.append((port, port))
			modes = self.getModeList(port)
			if len(modes):
				config.av.videomode[port] = ConfigSelection(choices=[mode for (mode, rates) in modes])
				config.av.autores_mode_sd[port] = ConfigSelection(choices=[mode for (mode, rates) in modes])
				config.av.autores_mode_hd[port] = ConfigSelection(choices=[mode for (mode, rates) in modes])
				config.av.autores_mode_fhd[port] = ConfigSelection(choices=[mode for (mode, rates) in modes])
				config.av.autores_mode_uhd[port] = ConfigSelection(choices=[mode for (mode, rates) in modes])
			for (mode, rates) in modes:
				rateList = []
				for rate in rates:
					if rate == "auto" and not BoxInfo.getItem("have24hz"):
						continue
					rateList.append((rate, rate))
				config.av.videorate[mode] = ConfigSelection(choices=rateList)
				config.av.autores_rate_sd[mode] = ConfigSelection(choices=rateList)
				config.av.autores_rate_hd[mode] = ConfigSelection(choices=rateList)
				config.av.autores_rate_fhd[mode] = ConfigSelection(choices=rateList)
				config.av.autores_rate_uhd[mode] = ConfigSelection(choices=rateList)
		config.av.videoport = ConfigSelection(choices=portList)
		config.av.aspectswitch = ConfigSubsection()
		config.av.aspectswitch.enabled = ConfigYesNo(default=False)
		defaults = (  # The preset values for the offset heights.
			0,
			62,  # 1.85:1
			100,  # 2.00:1
			144,  # 2.21:1
			170  # 2.35:1
		)
		config.av.aspectswitch.offsets = ConfigSubDict()
		for aspect in range(5):
			config.av.aspectswitch.offsets[str(aspect)] = ConfigInteger(default=defaults[aspect], limits=(0, 170))

	def isPortAvailable(self, port):  # Fix me!  What needs to be done here?
		return True

	def isModeAvailable(self, port, mode, rate, availableModes):  # Check if a high-level mode with a given rate is available.
		rate = self.rates[mode][rate]
		for mode in rate.values():
			if port != "HDMI":
				if mode not in availableModes:
					return False
			elif mode not in availableModes or mode not in self.modes_preferred:
				return False
		return True

	def isPortUsed(self, port):
		if port == "HDMI":
			self.readPreferredModes()
			return len(self.modes_preferred) != 0
		else:
			return True

	def isWidescreenMode(self, port, mode):  # This is only used in getOutputAspect.
		return mode in self.widescreenModes

	def getAspectRatioSetting(self):  # TODO AML.  What needs to be done here?
		return {
			"4_3_letterbox": 0,
			"4_3_panscan": 1,
			"16_9": 2,
			"16_9_always": 3,
			"16_10_letterbox": 4,
			"16_10_panscan": 5,
			"16_9_letterbox": 6
		}.get(config.av.aspectratio.value, config.av.aspectratio.value)

	def getFramebufferScale(self):
		return (1, 1)

	def getModeList(self, port):  # Get a list with all modes, with all rates, for a given port.
		results = []
		availableModes = self.readAvailableModes()
		for mode in self.modes[port]:
			rates = [rate for rate in self.rates[mode] if self.isModeAvailable(port, mode, rate, availableModes)]  # List all rates which are completely valid.
			if len(rates):  # If at least one rate is OK then add this mode.
				results.append((mode, rates))
		return results

	def getPortList(self):
		return [port for port in self.modes if self.isPortAvailable(port)]

	def setAspect(self, configElement):
		eAVControl.getInstance().setAspect(configElement.value, 1)

	def setAspectRatio(self, value):
		if value < 100:
			eAVControl.getInstance().setAspectRatio(value)
		else:  # Aspect switcher.
			value -= 100
			offset = config.av.aspectswitch.offsets[str(value)].value
			newTop = offset // 2
			newHeight = 576 - offset
			if value:
				newWidth = 720
			else:
				newTop = 0
				newWidth = 0
				newHeight = 0
			eAVControl.getInstance().setAspectRatio(2)  # 16:9.
			eAVControl.getInstance().setVideoSize(newTop, 0, newWidth, newHeight)

	def setColorFormat(self, value):
		if not self.current_port:
			self.current_port = config.av.videoport.value
		if self.current_port in ("YPbPr", "Scart-YPbPr"):
			eAVControl.getInstance().setColorFormat("yuv")
		elif self.current_port == "RCA":
			eAVControl.getInstance().setColorFormat("cvbs")
		else:
			eAVControl.getInstance().setColorFormat(value)

	def setConfiguredMode(self):
		port = config.av.videoport.value
		if port in config.av.videomode:
			mode = config.av.videomode[port].value
			if mode in config.av.videorate:
				rate = config.av.videorate[mode].value
				self.setMode(port, mode, rate)
			else:
				print("[AVSwitch] Current mode not available, not setting video mode!")
		else:
			print("[AVSwitch] Current port not available, not setting video mode!")

	def setInput(self, input):
		eAVControl.getInstance().setInput(input, 1)

	def setVideoModeDirect(self, mode):
		eAVControl.getInstance().setVideoMode(mode)

	def updateOSDCalibration(self):
		size = getDesktop(0).size()
		resolution = f"{size.width()}x{size.height()}"
		previousResolution = config.osd.calibrationResolution.value
		if previousResolution != resolution:
			if previousResolution:
				useAxis = useOSDPositionAxis()
				limits = [int(x) for x in eAVControl.getInstance().getOSDAxis().split()] if useAxis else (0, 0, 720, 576)
				positionConfig = (config.osd.dst_left, config.osd.dst_top, config.osd.dst_width, config.osd.dst_height)
				for configElement, default in zip(positionConfig, limits):
					if useAxis:
						configElement.setChoices(default=default, first=default - 255, last=default + 255)
					configElement.setValue(default)
					configElement.save()
				print(f"[AVSwitch] Reset OSD calibration after GUI resolution change from {previousResolution} to {resolution}.")
			# Adopt existing calibration on first use; subsequent resolution changes reset it.
			config.osd.calibrationResolution.value = resolution
			config.osd.calibrationResolution.save()
			configfile.save()

	def matchFrameRate(self, port, mode, rate, frameRate):
		if port != "HDMI" or rate not in ("auto", "multi"):
			return False
		match frameRate:
			case 23976 | 24000:
				refresh = 24 if rate == "auto" else 60
			case 25000 | 50000:
				refresh = 50
			case 29970 | 30000 | 59940 | 60000:
				refresh = 60
			case _:
				return False
		target = self.rates.get(mode, {}).get(rate, {}).get(refresh)
		if target and target in self.modes_preferred:
			eAVControl.getInstance().setMatchedVideoMode(target, frameRate in (23976, 29970, 59940))
			return True
		return False

	def setMode(self, port, mode, rate, force=None):
		print(f"[AVSwitch] Setting mode for port '{port}', mode '{mode}', rate '{rate}'.")
		modes = self.rates[mode][rate]
		selectedMode = next(iter(modes.values()), mode)
		mode50 = modes.get(50)
		mode60 = modes.get(60)
		mode24 = modes.get(24)
		if mode50 is None or force == 60:
			mode50 = mode60 or selectedMode
		if mode60 is None or force == 50:
			mode60 = mode50
		if mode24 is None or force:
			mode24 = mode60
			if force == 50:
				mode24 = mode50
		if not (AMLOGIC_SM1 and force is None and config.av.autores.value == "disabled" and self.matchFrameRate(port, mode, rate, eAVControl.getInstance().getFrameRate(0))):
			eAVControl.getInstance().setVideoModeMulti(mode50, mode60, mode24, 1)
		if useOSDPositionAxis():
			limits = [int(x) for x in eAVControl.getInstance().getOSDAxis(mode).split()]
			config.osd.dst_left.setChoices(default=limits[0], first=limits[0] - 255, last=limits[0] + 255)
			config.osd.dst_top.setChoices(default=limits[1], first=limits[1] - 255, last=limits[1] + 255)
			config.osd.dst_width.setChoices(default=limits[2], first=limits[2] - 255, last=limits[2] + 255)
			config.osd.dst_height.setChoices(default=limits[3], first=limits[3] - 255, last=limits[3] + 255)
			resetDreamNextGenOSDPositionIfStale(limits)
			print(f"[AVSwitch] Framebuffer mode '{getDesktop(0).size().width()}', OSD axis '{eAVControl.getInstance().getOSDAxis(mode)}'.")
		mainDC = gMainDC.getInstance()
		if mainDC:
			mainDC.refresh()
			desktop = getDesktop(0)
			if desktop:
				desktop.resize(desktop.size())
				desktop.paint()
		self.setColorFormat(config.av.colorformat.value)
		self.current_mode = mode
		self.current_port = port

	def setPolicy43(self, configElement):
		eAVControl.getInstance().setPolicy43(configElement.value, 1)

	def setPolicy169(self, configElement):
		eAVControl.getInstance().setPolicy169(configElement.value, 1)

	def setWss(self, configElement):
		eAVControl.getInstance().setWSS(configElement.value, 1)

	def saveMode(self, port, mode, rate):
		config.av.videoport.value = port
		config.av.videoport.save()
		if port in config.av.videomode:
			config.av.videomode[port].value = mode
			config.av.videomode[port].save()
		if mode in config.av.videorate:
			config.av.videorate[mode].value = rate
			config.av.videorate[mode].save()


# This is a dummy class to stop the constant re-instantiation of the AVSwitchBase class!
#
# NOTE: All code that uses a syntax like AVSwitch().getFramebufferScale() should
# 	be fixed to use avSwitch.getFramebufferScale(), that is use the existing
# 	instantiation of the class rather then creating a new instance!
# 	That is:
# 		from Components.AVSwitch import AVSwitch
# 		...
# 		AVSwitch().getFramebufferScale()
# 	should be changed to:
#		(1, 1)
#
class AVSwitch:
	def setInput(self, input):
		return avSwitch.setInput(input)

	def getAspectRatioSetting(self):
		return avSwitch.getAspectRatioSetting()

	def setAspectRatio(self, value):
		return avSwitch.setAspectRatio(value)

	def getFramebufferScale(self):
		return (1, 1)


def InitiVideomodeHotplug(**kwargs):
	global hotplug
	hotplug = VideomodeHotplug()


class VideomodeHotplug:
	def __init__(self):
		self.start()

	def start(self):
		avSwitch.on_hotplug.append(self.hotplug)

	def stop(self):
		avSwitch.on_hotplug.remove(self.hotplug)

	def hotplug(self, what):
		print(f"[AVSwitch] Hot-plug detected on port '{what}'.")
		port = config.av.videoport.value
		mode = config.av.videomode[port].value
		rate = config.av.videorate[mode].value
		availableModes = avSwitch.readAvailableModes()
		if not avSwitch.isModeAvailable(port, mode, rate, availableModes):
			print(f"[AVSwitch] VideoModeHoyplug: Mode for port '{port}', mode '{mode}', rate '{rate}' went away.")
			modeList = avSwitch.getModeList(port)
			if len(modeList):
				mode = modeList[0][0]
				rate = modeList[0][1]
				if isinstance(rate, list):  # FIXE: The rate needs to be a single value.
					print("[AVSwitch] ERROR: Rate is a list and needs to be a single value!")
					rate = rate[0]
				print(f"[AVSwitch] VideoModeHoyplug: Setting mode for port '{port}', mode '{mode}', rate '{rate}'.")
				avSwitch.setMode(port, mode, rate)
			else:
				print("[AVSwitch] VideoModeHoyplug: Sorry, no other mode is available (device unpluged?), nothing to do.")


avSwitch = AVSwitchBase()
iAVSwitch = avSwitch
hotplug = None
