from os import environ

from enigma import eTimer, eWidget, getDesktop, getGraphicsInfo, setAnimation_current, setAnimation_current_listbox, setAnimation_event, setAnimation_profiles, setAnimation_speed, setAnimation_toast_speed, supportsEGLAnimations

from Components.ActionMap import ActionMap
from Components.config import ConfigSelection, ConfigSelectionNumber, ConfigSubsection, ConfigYesNo, config
from Components.Label import Label
from Components.SystemInfo import BoxInfo
from Components.Sources.StaticText import StaticText
from Screens.MessageBox import MessageBox
from Screens.Screen import Screen
from Screens.Setup import Setup


def hasE2EGLAnimations():
	graphicsInfo = getGraphicsInfo()
	return bool(supportsEGLAnimations()
		and BoxInfo.getItem("e2egl", False)
		and graphicsInfo.get("backend", "") == "e2egl"
		and graphicsInfo.get("animations_supported", 0))


E2EGL_ANIMATIONS = hasE2EGLAnimations()

ANIMATION_DEFAULT = 15 if E2EGL_ANIMATIONS else 0
ANIMATION_SPEED_DEFAULT = 15
ANIMATION_TOAST_SPEED_DEFAULT = 10
ANIMATION_SPEED_MIN = 5 if BoxInfo.getItem("machinebuild") in ("dreamone", "dreamtwo") else 15
ANIMATION_SPEED_MAX = 30
ANIMATION_CLASSIC_GROUP = 100

ANIMATION_CHOICES = [
	(0, _("Disable Animations")),
	(15, _("Basis animation")),
	(16, _("Modern adaptive")),
	(17, _("Fade in / fade out")),
	(18, _("Dialog pop")),
	(19, _("Toast slide")),
	(20, _("Side sheet")),
	(21, _("Zoom and fade")),
	(ANIMATION_CLASSIC_GROUP, _("Classic animation")),
]

CLASSIC_ANIMATION_CHOICES = [
	(1, _("Simple fade")),
	(2, _("Simple zoom")),
	(3, _("Grow drop")),
	(4, _("Grow from left")),
	(5, _("Extrude from left")),
	(6, _("Popup")),
	(7, _("Slide drop")),
	(8, _("Slide from left")),
	(9, _("Slide left to right")),
	(10, _("Slide right to left")),
	(11, _("Slide top to bottom")),
	(12, _("Zoom from left")),
	(13, _("Zoom from right")),
	(14, _("Stripes")),
]


class InfoBarAnimations:
	CHOICES = [(0, _("Disabled")), (17, _("Fade in / fade out")), (22, _("Slide in from bottom / out to bottom")), (23, _("Slide from bottom with fade"))]
	NEVER_ANIMATE = {"Volume", "Mute", "Dish", "Dishpip", "RdsInfoDisplay", "PVRState", "TimeshiftState", "PictureInPicture", "UnhandledKey", "ServiceErrorPopup"}

	def applyScreen(self, screen):
		if not E2EGL_ANIMATIONS or not screen.instance:
			return
		if getattr(screen, "neverAnimate", False) or any(x.__name__ in self.NEVER_ANIMATE for x in type(screen).__mro__):
			screen.instance.setAnimationStyle(0)
			screen.instance.setContentAnimationAllowed(False)
			return
		if type(screen).__name__ == "ToastScreen":
			style = _animationSelectionValue(config.misc.animation.default)
			if config.misc.animation.profiles.value and style in (15, 16):
				style = _animationSelectionValue(config.misc.animation.toast)
			screen.instance.setAnimationStyle(style, int(config.misc.animation.toastDuration.value))
		profile = getattr(screen, "animationProfile", None)
		if E2EGL_ANIMATIONS and profile in ("infobar", "mediaInfobar") and screen.instance:
			style = int(getattr(config.misc.animation, profile).value)
			screen.instance.setAnimationStyle(style, int(config.misc.animation.infobarDuration.value))
			screen.infoBarGlesAnimation = style > 0


infoBarAnimations = InfoBarAnimations()


if not hasattr(config.misc, "animation"):
	config.misc.animation = ConfigSubsection()
config.misc.animation.default = ConfigSelection(choices=ANIMATION_CHOICES, default=ANIMATION_DEFAULT)
config.misc.animation.classic = ConfigSelection(choices=CLASSIC_ANIMATION_CHOICES, default=1)
config.misc.animation.speed = ConfigSelectionNumber(ANIMATION_SPEED_MIN, ANIMATION_SPEED_MAX, 1, default=ANIMATION_SPEED_DEFAULT)
config.misc.animation.toast_speed = ConfigSelectionNumber(5, ANIMATION_SPEED_MAX, 1, default=ANIMATION_TOAST_SPEED_DEFAULT)
config.misc.animation.listbox = ConfigYesNo(default=False)
# An image can turn these on by default with environment variables.
config.misc.animation.eventBased = ConfigYesNo(default=environ.get("E2EGL_EVENT_ANIMATION", "").startswith("1"))
config.misc.animation.vsync = ConfigYesNo(default=environ.get("E2EGL_VSYNC_PACING", "").startswith("1"))
config.misc.animation.profiles = ConfigYesNo(default=True)
config.misc.animation.dialog = ConfigSelection(choices=ANIMATION_CHOICES, default=18)
config.misc.animation.popup = ConfigSelection(choices=ANIMATION_CHOICES, default=16)
config.misc.animation.toast = ConfigSelection(choices=ANIMATION_CHOICES, default=17 if E2EGL_ANIMATIONS else 0)
config.misc.animation.infobar = ConfigSelection(choices=InfoBarAnimations.CHOICES, default=0)
config.misc.animation.mediaInfobar = ConfigSelection(choices=InfoBarAnimations.CHOICES, default=0)
config.misc.animation.infobarDuration = ConfigSelectionNumber(100, 1000, 50, default=250)
config.misc.animation.widgetContent = ConfigYesNo(default=False)
config.misc.animation.widgetDuration = ConfigSelectionNumber(50, 1000, 50, default=400)
config.misc.animation.widgetMemory = ConfigSelection(choices=[(str(x), f"{x} MiB") for x in (8, 16, 32, 64, 128)], default="32")
config.misc.animation.displayWidgets = ConfigYesNo(default=False)
config.misc.animation.wizardSteps = ConfigYesNo(default=False)
config.misc.animation.pictureFade = ConfigYesNo(default=False)
config.misc.animation.pictureDuration = ConfigSelectionNumber(250, 2500, 250, default=2000)
config.misc.animation.toastDuration = ConfigSelectionNumber(100, 1000, 50, default=300)
BoxInfo.setItem("ContentAnimationDisplay", bool(getDesktop(1) and getDesktop(1).supportsContentAnimations()))
BoxInfo.setItem("AnimationVsync", bool(E2EGL_ANIMATIONS and getGraphicsInfo().get("vsync_supported", 0)))

ANIMATION_CONFIGS = (
	config.misc.animation.default,
	config.misc.animation.classic,
	config.misc.animation.speed,
	config.misc.animation.toast_speed,
	config.misc.animation.listbox,
	config.misc.animation.eventBased,
	config.misc.animation.vsync,
	config.misc.animation.profiles,
	config.misc.animation.dialog,
	config.misc.animation.popup,
	config.misc.animation.toast,
	config.misc.animation.infobar,
	config.misc.animation.mediaInfobar,
	config.misc.animation.infobarDuration,
	config.misc.animation.widgetContent,
	config.misc.animation.widgetDuration,
	config.misc.animation.widgetMemory,
	config.misc.animation.displayWidgets,
	config.misc.animation.wizardSteps,
	config.misc.animation.pictureFade,
	config.misc.animation.pictureDuration,
	config.misc.animation.toastDuration,
)

animationPaused = False
origShow = None
origDoClose = None


def _animationValue(configElement):
	try:
		return int(configElement.value)
	except (TypeError, ValueError):
		return 0


def _animationSelectionValue(configElement):
	value = _animationValue(configElement)
	return _animationValue(config.misc.animation.classic) if value == ANIMATION_CLASSIC_GROUP else value


def applyAnimationSettings():
	eWidget.setContentAnimationDefaults(config.misc.animation.widgetContent.value, int(config.misc.animation.widgetDuration.value), int(config.misc.animation.widgetMemory.value), config.misc.animation.displayWidgets.value)
	setAnimation_current(_animationSelectionValue(config.misc.animation.default))
	setAnimation_speed(int(config.misc.animation.speed.value))
	setAnimation_toast_speed(int(config.misc.animation.toast_speed.value))
	setAnimation_current_listbox(1 if config.misc.animation.listbox.value else 0)
	setAnimation_event(1 if config.misc.animation.eventBased.value else 0, 1 if config.misc.animation.vsync.value else 0)
	setAnimation_profiles(
		1 if config.misc.animation.profiles.value else 0,
		_animationSelectionValue(config.misc.animation.dialog),
		_animationSelectionValue(config.misc.animation.popup),
		_animationSelectionValue(config.misc.animation.toast))


class AnimationSetup(Setup):
	def __init__(self, session):
		Setup.__init__(self, session, "AnimationSetup")
		if "key_blue" not in self:
			self["key_blue"] = StaticText(_("Preview"))
		else:
			self["key_blue"].setText(_("Preview"))
		self["animationActions"] = ActionMap(["ColorActions"], {
			"blue": self.keyPreview
		}, -2)
		self.addSaveNotifier(applyAnimationSettings)
		self.onClose.append(applyAnimationSettings)

	def changedEntry(self):
		Setup.changedEntry(self)
		if self.getCurrentItem() in ANIMATION_CONFIGS:
			applyAnimationSettings()

	def saveAll(self):
		for item in ANIMATION_CONFIGS:
			item.save()
		return Setup.saveAll(self)

	def keyCancel(self):
		self.cancelAnimationSetup(())

	def closeRecursive(self):
		self.cancelAnimationSetup((True,))

	def cancelAnimationSetup(self, closeParameters):
		if any(item.isChanged() for item in ANIMATION_CONFIGS):
			self.closeParameters = closeParameters
			self.session.openWithCallback(self.cancelConfirm, MessageBox, self.cancelMsg, default=False, type=MessageBox.TYPE_YESNO)
		else:
			self.close(*closeParameters)

	def cancelConfirm(self, result):
		if not result:
			return
		for item in ANIMATION_CONFIGS:
			item.cancel()
		applyAnimationSettings()
		if not hasattr(self, "closeParameters"):
			self.closeParameters = ()
		self.close(*self.closeParameters)

	def keyPreview(self):
		current = self.getCurrentItem()
		if current in (config.misc.animation.infobar, config.misc.animation.mediaInfobar, config.misc.animation.infobarDuration):
			profile = "mediaInfobar" if current is config.misc.animation.mediaInfobar else "infobar"
			self.session.open(InfoBarAnimationPreview, profile)
			return
		if current in (config.misc.animation.widgetContent, config.misc.animation.widgetDuration, config.misc.animation.widgetMemory):
			self.session.open(ContentAnimationPreview)
			return
		if current in (config.misc.animation.default, config.misc.animation.classic, config.misc.animation.dialog, config.misc.animation.popup, config.misc.animation.toast):
			previewAnimation = _animationSelectionValue(current)
		else:
			previewAnimation = _animationSelectionValue(config.misc.animation.default)
		setAnimation_current(previewAnimation)
		self.session.openWithCallback(self.previewClosed, MessageBox, _("Animation preview"), MessageBox.TYPE_INFO, timeout=3)

	def previewClosed(self, *result):
		applyAnimationSettings()


class ContentAnimationPreview(Screen):
	def __init__(self, session):
		Screen.__init__(self, session)
		self.skin = '<screen name="ContentAnimationPreview" position="center,center" size="700,240" title="Content animation"><widget name="text" position="30,30" size="640,180" font="Regular;32" foregroundColor="#00ffffff" transparent="1" /></screen>'
		self["text"] = Label(_("First content"))
		self["actions"] = ActionMap(["OkCancelActions"], {"ok": self.close, "cancel": self.close}, -1)
		self.version = 0
		self.previewTimer = eTimer()
		self.previewTimer.callback.append(self.changeContent)
		self.onLayoutFinish.append(self.startPreview)
		self.onClose.append(self.stopPreview)

	def startPreview(self):
		self["text"].instance.setContentAnimation(int(config.misc.animation.widgetDuration.value) if config.misc.animation.widgetContent.value else 0)
		self.previewTimer.start(1200)

	def changeContent(self):
		self.version += 1
		if self.version >= 5:
			self.close()
		else:
			self["text"].setText(_("Second content") if self.version % 2 else _("First content"))

	def stopPreview(self):
		self.previewTimer.stop()
		self.previewTimer.callback.remove(self.changeContent)


class InfoBarAnimationPreview(Screen):
	def __init__(self, session, profile):
		Screen.__init__(self, session)
		self.animationProfile = profile
		desktopSize = getDesktop(0).size()
		width, height = desktopSize.width(), desktopSize.height()
		margin, panelHeight = width // 30, height // 5
		# Dedicated bottom panel: the normal message-box preview has the wrong geometry.
		self.skin = f'<screen name="InfoBarAnimationPreview" position="{margin},{height - panelHeight - margin}" size="{width - 2 * margin},{panelHeight}" flags="wfNoBorder" backgroundColor="#30102030"><widget name="text" position="{margin},{margin}" size="{width - 4 * margin},{panelHeight - 2 * margin}" font="Regular;{max(20, height // 35)}" foregroundColor="#00ffffff" transparent="1" /></screen>'
		self["text"] = Label(_("InfoBar animation preview\nThe panel hides automatically after three seconds. Press OK or EXIT to close."))
		self["actions"] = ActionMap(["OkCancelActions"], {"ok": self.close, "cancel": self.close}, -1)
		self.previewTimer = eTimer()
		self.previewTimer.callback.append(self.close)
		self.onExecBegin.append(self.startPreview)
		self.onClose.append(self.stopPreview)

	def startPreview(self):
		self.previewTimer.start(3000, True)

	def stopPreview(self):
		self.previewTimer.stop()
		self.previewTimer.callback.remove(self.close)


def checkAttrib(screen, paused):
	global animationPaused
	if animationPaused is paused and hasattr(screen, "skinAttributes") and screen.skinAttributes:
		for (attr, value) in screen.skinAttributes:
			if attr == "animationPaused" and value in ("1", "on"):
				return True
	return False


def screenShow(screen):
	global animationPaused
	if animationPaused:
		setAnimation_current(0)

	infoBarAnimations.applyScreen(screen)
	origShow(screen)

	if checkAttrib(screen, False):
		animationPaused = True


def screenDoClose(screen):
	global animationPaused
	if checkAttrib(screen, True):
		animationPaused = False
		applyAnimationSettings()
	origDoClose(screen)


def InitAnimationSetup():
	applyAnimationSettings()

	if not E2EGL_ANIMATIONS:
		return

	global origShow, origDoClose
	if origShow is None:
		origShow = Screen.show
	if origDoClose is None:
		origDoClose = Screen.doClose
	Screen.show = screenShow
	Screen.doClose = screenDoClose
