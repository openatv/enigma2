# Shape check run: draws translucent and opaque rounded shapes at exact pixel
# sizes, captures the OSD from /tmp/e2egl-osd.socket at several OSD scales and
# fails every pixel that was drawn twice. Needs no reference capture.
from json import dump
from os import makedirs, replace
from os.path import join
from socket import AF_UNIX, SOCK_STREAM, socket
from threading import Thread
from time import monotonic, strftime

from enigma import RT_HALIGN_LEFT, RT_VALIGN_CENTER, eAVControl, eListboxPythonMultiContent, eTimer, gFont, getDesktop, getGraphicsInfo

from Components.ActionMap import ActionMap
from Components.config import config
from Components.Label import Label
from Components.MenuList import MenuList
from Components.MultiContent import MultiContentEntryText
from Screens.Screen import Screen

from . import shapecheck

CAPTURE_SOCKET = "/tmp/e2egl-osd.socket"
SHEET_TOP = 120
SETTLE_MS = 800
RECAPTURE_MS = 250
STABLE_TRIES = 8
VERDICTS = {"passed": "OK", "failed": "FEHLER", "inconclusive": "UNKLAR"}


def readCapture():
	with socket(AF_UNIX, SOCK_STREAM) as client:
		client.settimeout(10)
		client.connect(CAPTURE_SOCKET)
		chunks = []
		while True:
			chunk = client.recv(1 << 20)
			if not chunk:
				break
			chunks.append(chunk)
	return b"".join(chunks)


def restoreOSDPosition():
	# As the OSD calibration applies it.
	eAVControl.getInstance().setOSDPosition(config.osd.dst_left.value, config.osd.dst_top.value, config.osd.dst_width.value, config.osd.dst_height.value, 1)


class ShapeSheet(Screen):
	# One list entry holds every shape: MultiContent passes sizes and corner
	# radii to the painter unchanged, unlike widgets, which clamp the radius.
	def __init__(self, session, placed, width, height, title, onAbort):
		Screen.__init__(self, session)
		self["actions"] = ActionMap(["OkCancelActions", "ColorActions"], {"cancel": onAbort, "red": onAbort}, -1)
		background = f"#{shapecheck.BACKGROUND:08x}"
		self.skin = f'''<screen name="GlesShapeSheet" position="0,0" size="{width},{height}" resolution="{width},{height}" flags="wfNoBorder" backgroundColor="{background}">
			<widget name="shapes" position="0,0" size="{width},{height}" backgroundColor="{background}" backgroundColorSelected="{background}" foregroundColor="#00a0a0a0" foregroundColorSelected="#00a0a0a0" selection="0" scrollbarMode="showNever" />
		</screen>'''
		entry = [None]
		for mode, _ in shapecheck.MODES:
			left = min(item["x"] for item in placed if item["mode"] == mode)
			label = "Durchscheinend (Source-over)" if mode == "blended" else "Deckend (Ersetzen)"
			entry.append(MultiContentEntryText(pos=(left, SHEET_TOP - 56), size=(width // 2 - 64, 40), font=0, flags=RT_HALIGN_LEFT | RT_VALIGN_CENTER, text=label))
		entry.append(MultiContentEntryText(pos=(48, 24), size=(width - 96, 40), font=0, flags=RT_HALIGN_LEFT | RT_VALIGN_CENTER, text=title))
		for item in placed:
			entry.append(MultiContentEntryText(pos=(item["x"], item["y"]), size=(item["w"], item["h"]), font=0, text="", backcolor=item["color"], backcolor_sel=item["color"], cornerRadius=item["radius"], cornerEdges=item["edges"]))
		self["shapes"] = MenuList([entry], content=eListboxPythonMultiContent)
		self["shapes"].l.setFont(0, gFont("Regular", 26))
		self["shapes"].l.setItemHeight(height)
		self.onLayoutFinish.append(self.layoutFinished)

	def layoutFinished(self):
		self.setAnimationMode(0)


class ShapeCheckScreen(Screen):
	def __init__(self, session, autoStart=False, onDone=None):
		Screen.__init__(self, session)
		self.onDone = onDone
		size = getDesktop(0).size()
		self.width, self.height = size.width(), size.height()
		self.baseDirectory = join(config.crash.debug_path.value, "gles-testlab", "shapes")
		self.skin = f'''<screen name="GlesShapeCheck" position="0,0" size="{self.width},{self.height}" resolution="1920,1080" flags="wfNoBorder" backgroundColor="#00101928">
			<widget name="title" position="64,44" size="1792,60" font="Regular;38" foregroundColor="#00eef4ff" transparent="1" />
			<widget name="status" position="64,130" size="1792,840" font="Regular;26" foregroundColor="#00eef4ff" transparent="1" />
			<widget name="footer" position="64,1010" size="1792,42" font="Regular;25" foregroundColor="#00eef4ff" transparent="1" />
		</screen>'''
		self["title"] = Label("GLES TestLab · Formen-Prüfung")
		self["status"] = Label()
		self["footer"] = Label("ROT Beenden     GRÜN Lauf starten")
		self["actions"] = ActionMap(["ColorActions", "OkCancelActions"], {"cancel": self.close, "red": self.close, "green": self.start}, -1)
		self.timer = eTimer()
		self.timer.callback.append(self.step)
		self.pollTimer = eTimer()
		self.pollTimer.callback.append(self.pollCapture)
		self.steps = []
		self.running = False
		self.osdChanged = False
		self.sheet = None
		self.capture = None
		self.onLayoutFinish.append(self.showIntro)
		if autoStart:
			# The sheet is a screen of its own: open it from the main loop, not inside this open.
			self.startTimer = eTimer()
			self.startTimer.callback.append(self.start)
			self.onFirstExecBegin.append(lambda: self.startTimer.start(0, True))
		self.onClose.append(self.cleanup)

	def showIntro(self):
		self["status"].setText(
			"Zeichnet abgerundete Rechtecke und Pillen in exakten Pixelgrößen, durchscheinend und deckend, "
			"und prüft in der OSD-Aufnahme, dass kein Pixel doppelt gezeichnet wurde.\n"
			"Ungerade Seiten mit einem Radius von mindestens der halben Seite lassen die Eckquadrate aufeinandertreffen.\n"
			"Mit erhaltenem Bildpuffer (preserved swap) zusätzlich bei verkleinertem OSD (2/3 und 3/4); "
			"die OSD-Position wird danach wiederhergestellt.\n"
			f"Ergebnisse: {self.baseDirectory}/<Lauf>/result.json und eine PNG je Maßstab.")

	def start(self):
		if self.running:
			return
		info = getGraphicsInfo()
		if info.get("backend") != "e2egl":
			self.abort("Nur mit dem GLES-Renderer (e2egl): die Aufnahme kommt aus dessen OSD-Socket.")
			return
		self.logicalSize = (int(info.get("logical_width") or self.width), int(info.get("logical_height") or self.height))
		self.preserved = bool(info.get("preserved_swap"))
		try:
			self.placed = shapecheck.layout(self.width, self.height, SHEET_TOP)
		except ValueError as error:
			self.abort(f"Layout passt nicht: {error}")
			return
		self.runId = strftime("%Y%m%d-%H%M%S")
		self.directory = join(self.baseDirectory, self.runId)
		try:
			makedirs(self.directory, exist_ok=True)
		except OSError as error:
			self.abort(f"Ergebnisordner nicht anlegbar: {error}")
			return
		self.started = monotonic()
		self.results = []
		self.unstable = []
		self.running = True
		# The scene path captures the unscaled scene, so only 1:1 shows the drawing.
		scales = shapecheck.SCALES if self.preserved else shapecheck.SCALES[:1]
		self.steps = []
		for scale in scales:
			self.steps += [("osd", scale), ("open", scale), ("capture", scale), ("close", None)]
		self.steps += [("restore", None), ("finish", None)]
		self["status"].setText("Lauf gestartet …")
		self.step()

	def osdSize(self, scale):
		numerator, denominator = scale
		return (self.logicalSize[0] * numerator // denominator, self.logicalSize[1] * numerator // denominator)

	def step(self):
		self.timer.stop()
		if not self.steps:
			return
		action, argument = self.steps.pop(0)
		if action == "osd":
			# Also 1:1 explicitly: a calibrated OSD is not.
			width, height = self.osdSize(argument)
			eAVControl.getInstance().setOSDPosition(0, 0, width, height, 1)
			self.osdChanged = True
			self.timer.start(SETTLE_MS, True)
		elif action == "open":
			title = f"Formen-Prüfung · OSD {argument[0]}/{argument[1]}"
			self.sheet = self.session.open(ShapeSheet, self.placed, self.width, self.height, title, lambda: self.abort("Abbruch durch Benutzer"))
			self.timer.start(SETTLE_MS, True)
		elif action == "capture":
			self.scale = argument
			self.previous = None
			self.tries = 0
			self.startCapture()
		elif action == "recapture":
			self.startCapture()
		elif action == "close":
			self.sheet.close()
			self.sheet = None
			self.timer.start(100, True)
		elif action == "restore":
			restoreOSDPosition()
			self.osdChanged = False
			self.timer.start(SETTLE_MS, True)
		elif action == "finish":
			self.finish()

	# Capturing in a thread; the timer polls for the result.

	def startCapture(self):
		self.capture = None
		Thread(target=self.captureWorker, daemon=True).start()
		self.pollTimer.start(50, False)

	def captureWorker(self):
		try:
			self.capture = ("ok", readCapture())
		except Exception as error:  # Reported in the run, not raised in a thread.
			self.capture = ("error", str(error))

	def pollCapture(self):
		if self.capture is None:
			return
		self.pollTimer.stop()
		status, data = self.capture
		if status != "ok":
			self.abort(f"Aufnahme über {CAPTURE_SOCKET} fehlgeschlagen: {data}")
			return
		try:
			width, height, stride, pixels = shapecheck.parseCapture(data)
		except ValueError as error:
			self.abort(str(error))
			return
		osdSize = self.osdSize(self.scale) if self.preserved else None
		rects = [shapecheck.captureRect(item, (width, height), self.logicalSize, osdSize) for item in self.placed]
		crops = [shapecheck.crop(pixels, stride, *rect) for rect in rects]
		self.tries += 1
		# The sheet may still be painting: accept two equal captures in a row.
		if crops != self.previous and self.tries < STABLE_TRIES:
			self.previous = crops
			self.steps.insert(0, ("recapture", None))
			self.timer.start(RECAPTURE_MS, True)
			return
		scaleName = f"{self.scale[0]}x{self.scale[1]}"
		if crops != self.previous:
			self.unstable.append(scaleName)
		for item, rect in zip(self.placed, rects):
			result = shapecheck.checkShape(pixels, stride, rect)
			result.update({"id": item["id"], "scale": scaleName, "size": [item["w"], item["h"]], "radius": item["radius"], "edges": item["edges"]})
			self.results.append(result)
		try:
			with open(join(self.directory, f"capture-{scaleName}.png"), "wb") as pngFile:
				pngFile.write(shapecheck.encodePng(bytes(shapecheck.crop(pixels, stride, 0, 0, width, height)), width, height))
		except OSError as error:
			print(f"[GlesTestLab] Formen-Prüfung: PNG nicht gespeichert: {error}")
		self.captureSize = (width, height)
		self.timer.start(10, True)

	def failures(self):
		return [result for result in self.results if result["doubled"] or not result["visible"]]

	def finish(self):
		failed = self.failures()
		# Shapes may have changed between captures: no verdict, even without doubled pixels.
		status = "failed" if failed else "inconclusive" if self.unstable else "passed"
		metadata = {
			"runId": self.runId,
			"desktop": [self.width, self.height],
			"logical": list(self.logicalSize),
			"capture": list(getattr(self, "captureSize", ())),
			"preservedSwap": self.preserved,
			"graphics": dict(getGraphicsInfo()),
			"skin": config.skin.primary_skin.value,
			"tolerance": shapecheck.TOLERANCE,
			"status": status,
			"unstable": self.unstable,
			"seconds": round(monotonic() - self.started, 1),
		}
		path = join(self.directory, "result.json")
		try:
			with open(f"{path}.tmp", "w") as resultFile:
				dump({"metadata": metadata, "shapes": self.results}, resultFile, indent=1)
			replace(f"{path}.tmp", path)
		except OSError as error:
			path = f"nicht gespeichert: {error}"
		self.running = False
		lines = [f"{VERDICTS[status]} · {len(self.results)} Formen · {metadata['seconds']} s · Aufnahme {metadata['capture']}"]
		if not self.preserved:
			lines.append("Szenenpfad: nur 1:1 geprüft, die Aufnahme zeigt die Szene unskaliert.")
		for result in failed[:12]:
			reason = f"{result['doubled']} Pixel doppelt, zuerst bei {result['firstDoubled']}" if result["doubled"] else "Füllung nicht sichtbar"
			lines.append(f"{result['scale']} {result['id']}: {reason} (Füllung {result['fill']}, Höchstwert {result['highest']})")
		if len(failed) > 12:
			lines.append(f"… und {len(failed) - 12} weitere")
		if self.unstable:
			lines.append(f"Nicht stabil, kein Urteil: {', '.join(self.unstable)}")
		lines.append(f"Ergebnis: {path}")
		self["status"].setText("\n".join(lines))
		if self.onDone:
			self.onDone({"status": status, "result": path, "failed": len(failed), "shapes": len(self.results)})

	def abort(self, message):
		self.steps = []
		self.timer.stop()
		self.pollTimer.stop()
		if self.sheet:
			self.sheet.close()
			self.sheet = None
		if self.osdChanged:
			restoreOSDPosition()
			self.osdChanged = False
		self.running = False
		self["status"].setText(f"Abgebrochen: {message}")
		if self.onDone:
			self.onDone({"status": "aborted", "error": message})

	def cleanup(self):
		self.steps = []
		self.timer.stop()
		self.pollTimer.stop()
		if self.sheet:
			self.sheet.close()
			self.sheet = None
		if self.osdChanged:
			restoreOSDPosition()
			self.osdChanged = False
