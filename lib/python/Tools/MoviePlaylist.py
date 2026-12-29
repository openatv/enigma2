from json import dumps, loads
from os import fsync, unlink
from os.path import dirname, exists, isabs, join, normpath, splitext
from re import IGNORECASE, match
from urllib.parse import unquote

from Components.config import config
from Components.FileList import AUDIO_EXTENSIONS, MOVIE_EXTENSIONS
from Screens.MessageBox import MessageBox
from Tools.Directories import SCOPE_CONFIG, resolveFilename
from Tools.MovieFileOperations import writeMovieText
from Tools.Notifications import AddPopup


class MoviePlayQueue:
	LIMIT = 1024

	def __init__(self):
		self.items = []
		self.enabled = None

	def configure(self):
		enabled = config.movielist.rememberQueue.value
		if enabled == self.enabled:
			return
		previous = self.enabled
		self.enabled = enabled
		path = resolveFilename(SCOPE_CONFIG, "moviequeue.json")
		try:
			if enabled:
				if not self.items:
					try:
						with open(path, encoding="utf-8") as stream:
							text = stream.read(1024 * 1024 + 1)
					except FileNotFoundError:
						text = "[]"
					if len(text) > 1024 * 1024:
						raise ValueError("Saved movie queue is too large")
					items = loads(text)
					if not isinstance(items, list) or len(items) > self.LIMIT:
						raise ValueError("Invalid saved movie queue")
					self.items = [{"path": x["path"], "title": x.get("title", "")[:1024]} for x in items if isinstance(x, dict) and isinstance(x.get("path"), str) and isabs(x["path"]) and len(x["path"]) < 4096 and "\0" not in x["path"] and splitext(x["path"])[1].lower() in MOVIE_EXTENSIONS | AUDIO_EXTENSIONS and isinstance(x.get("title", ""), str)]
				self.changed()
			elif previous:
				try:
					unlink(path)
				except FileNotFoundError:
					pass
		except (OSError, ValueError) as error:
			print(f"[MoviePlaylist] Unable to restore movie queue: {error}")

	def changed(self):
		if self.enabled:
			try:
				text = dumps(self.items, ensure_ascii=False)
				if len(text) > 1024 * 1024:
					raise ValueError("Saved movie queue is too large")
				writeMovieText(resolveFilename(SCOPE_CONFIG, "moviequeue.json"), text)
			except (OSError, ValueError) as error:
				print(f"[MoviePlaylist] Unable to save movie queue: {error}")

	def add(self, items):
		known = {x["path"] for x in self.items}
		for item in items:
			if item["path"] not in known and len(self.items) < self.LIMIT:
				self.items.append(dict(item))
				known.add(item["path"])
		self.changed()

	def parseM3U(self, lines):
		title = ""
		for line in lines:
			if line.startswith("#EXTINF:"):
				title = line.partition(",")[2]
			elif line and not line.startswith("#"):
				yield line, title
				title = ""

	def parsePLS(self, lines):
		files = {}
		titles = {}
		for line in lines:
			found = match(r"(File|Title)(\d+)\s*=\s*(.*)", line, IGNORECASE)
			if found:
				(files if found[1].lower() == "file" else titles)[int(found[2])] = found[3]
		for number in sorted(files):
			if files[number]:
				yield files[number], titles.get(number, "")

	def parseE2PLS(self, lines):
		for line in lines:
			fields = line.split(":", 10)  # Ten service reference fields are followed by the path and an optional name.
			if len(fields) == 11 and fields[10]:
				path, separator, title = (fields[10], "", "") if "://" in fields[10] else fields[10].partition(":")
				yield unquote(path), unquote(title)

	def readPlaylist(self, path):
		if not isabs(path):
			raise ValueError(_("Select an absolute playlist path."))
		with open(path, encoding="utf-8-sig") as stream:
			text = stream.read(1024 * 1024 + 1)
		if len(text) > 1024 * 1024:
			raise ValueError(_("The playlist is too large."))
		items = []
		parser = {".pls": self.parsePLS, ".e2pls": self.parseE2PLS}.get(splitext(path)[1].lower(), self.parseM3U)
		for entry, title in parser(x.strip() for x in text.splitlines()):
			if "://" in entry or "\0" in entry:
				raise ValueError(_("Movie playlists support local files and mounted storage only."))
			items.append({"path": normpath(entry if isabs(entry) else join(dirname(path), entry)), "title": title})
			if len(items) > self.LIMIT:
				raise ValueError(_("The playlist contains too many movies."))
		return items

	def findPlayable(self, services, indexes):
		# Returns the first index whose file exists, or None, and the number of missing files before it.
		skipped = 0
		result = None
		for index in indexes:
			path = services[index].getPath()
			if not path.startswith("/") or exists(path):  # Streams and Blu-ray services have no plain path.
				result = index
				break
			print(f"[MoviePlaylist] Skipping missing file '{path}'.")
			skipped += 1
		return result, skipped

	def showSkipped(self, count):
		if count:
			AddPopup(text=ngettext("%d missing file was skipped.", "%d missing files were skipped.", count) % count, type=MessageBox.TYPE_INFO, timeout=5)

	def writePlaylist(self, path, items, overwrite=False):
		if not isabs(path) or not path.lower().endswith((".m3u", ".m3u8")):
			raise ValueError(_("Use an absolute filename ending in .m3u or .m3u8."))
		lines = ["#EXTM3U"]
		for item in items:
			if any(x in item["path"] for x in ("\n", "\r", "\0")):
				raise ValueError(_("A movie filename cannot be represented in M3U format."))
			lines.extend((f"#EXTINF:-1,{item.get('title', '').replace(chr(10), ' ').replace(chr(13), ' ')}", item["path"]))
		text = "\n".join(lines) + "\n"
		if overwrite:
			return writeMovieText(path, text)
		created = False
		try:
			with open(path, "x", encoding="utf-8") as stream:
				created = True
				stream.write(text)
				stream.flush()
				fsync(stream.fileno())
		except Exception:
			if created:
				unlink(path)
			raise
		return None


moviePlayQueue = MoviePlayQueue()
