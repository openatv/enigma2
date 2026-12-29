from datetime import datetime, timezone
from errno import EACCES, EEXIST, EINVAL, ENOTSUP, EROFS, EXDEV
from json import dumps, loads
from os import O_RDONLY, close, fsync, link, listdir, name as osName, open as openDescriptor, replace, stat, unlink, walk
from os.path import basename, dirname, getmtime, isdir, isfile, islink, join, lexists, normpath, splitext
from re import fullmatch
from shutil import copystat
from struct import Struct
from threading import RLock
from time import time
from uuid import uuid4

from enigma import iDVBMetaFile

from Components.Task import Job, PythonTask
from Tools.Directories import SCOPE_CONFIG, resolveFilename
from Tools.EITFile import EITFile
from Tools.MovieInfoParser import MovieMetaInfo
from Tools.Trashcan import TRASHCAN, createTrashcan, trashcanIndex, trashcanStorage


MOVIE_LOCK_FILE = "dir.lock"


def isMovieFolderLocked(path):
	# A lock also covers all subfolders, except for the trashcan.
	path = normpath(path)
	locked = False
	while not locked and basename(path) != TRASHCAN:
		locked = lexists(join(path, MOVIE_LOCK_FILE))
		parent = dirname(path)
		if parent == path:
			break
		path = parent
	return locked


def hasLockedMovieFolder(path):
	return any(MOVIE_LOCK_FILE in files for root, dirs, files in walk(path))


class MovieFileBundle:
	FULL_SUFFIXES = (".meta", ".cuts", ".ap", ".sc")
	BASE_SUFFIXES = (".eit", ".srt", ".ass", ".ssa", ".vtt", ".sub", ".idx", ".txt", ".info", ".nfo", ".jpg", ".jpeg", ".png")

	def __init__(self, path, directoryNames=None, allowShared=False, allowDirectory=False):
		self.path = normpath(path)
		self.isDirectory = allowDirectory and isdir(self.path)
		if not (isfile(self.path) or self.isDirectory) or islink(self.path):
			raise ValueError(_("File operations require a regular movie file."))
		self.base = splitext(self.path)[0]
		if isMovieFolderLocked(dirname(self.path)):
			raise ValueError(_("This directory is locked for movie file changes."))
		if self.isDirectory:
			if hasLockedMovieFolder(self.path):
				raise ValueError(_("This directory is locked for movie file changes."))
			self.files = [self.path]
			self.snapshot = {self.path: self.signature(self.path)}
			return
		candidates = {f"{self.path}{suffix}" for suffix in self.FULL_SUFFIXES + self.BASE_SUFFIXES}
		candidates.update(f"{self.base}{suffix}" for suffix in self.BASE_SUFFIXES)
		if directoryNames is None:
			directoryNames = listdir(dirname(self.path))
		if self.path.lower().endswith(".ts"):
			prefix = f"{basename(self.path)}."
			candidates.update(join(dirname(self.path), name) for name in directoryNames if name.startswith(prefix) and len(name[len(prefix):]) == 3 and name[len(prefix):].isdigit())
		for prefix in (f"{basename(self.path)}.", f"{basename(self.base)}."):
			candidates.update(join(dirname(self.path), name) for name in directoryNames if name.startswith(prefix) and fullmatch(r"(?:[a-zA-Z]{2,3}(?:[-_][a-zA-Z]{2,4})?(?:\.(?:forced|sdh|cc))?|forced|sdh|cc)\.(?:srt|ass|ssa|vtt|sub|idx)", name[len(prefix):]))
		self.files = sorted(path for path in candidates if isfile(path) and path != self.path) + [self.path]
		# A shared basename can belong to two media variants; do not take its companions away.
		shared = [path for path in self.files if not path.startswith(self.path)]
		if shared and not allowShared:
			for extension in (".ts", ".mkv", ".mp4", ".avi", ".mov", ".m2ts", ".iso"):
				other = f"{self.base}{extension}"
				if other != self.path and isfile(other):
					raise ValueError(_("Companion files are shared by multiple media files. Rename or move the variants separately after resolving their companion files."))
		if any(islink(path) for path in self.files):
			raise ValueError(_("A movie companion file is a symbolic link."))
		self.snapshot = {path: self.signature(path) for path in self.files}
		if time() - stat(self.path).st_mtime < 5:
			raise ValueError(_("The movie file is still being written. Try again later."))

	def signature(self, path):
		status = stat(path)
		return status.st_dev, status.st_ino, status.st_size, status.st_mtime_ns

	def checkUnchanged(self):
		if any(self.signature(path) != signature for path, signature in self.snapshot.items()):
			raise ValueError(_("The recording changed while the operation was running."))

	def destinations(self, target):
		target = normpath(target)
		if target == self.path:
			raise ValueError(_("Source and destination are identical."))
		targetBase = splitext(target)[0]
		pairs = [(path, f"{target}{path[len(self.path):]}" if path.startswith(self.path) else f"{targetBase}{path[len(self.base):]}") for path in self.files]
		if len({destination for path, destination in pairs}) != len(pairs):
			raise ValueError(_("Ambiguous companion file names."))
		if any(lexists(destination) for path, destination in pairs):
			raise FileExistsError(_("A destination file already exists. No files were overwritten."))
		return pairs


def syncMovieDirectory(path):
	if osName == "posix":
		descriptor = openDescriptor(dirname(path), O_RDONLY)
		try:
			try:
				fsync(descriptor)
			except OSError as error:
				if error.errno not in (EINVAL, ENOTSUP):
					raise
		finally:
			close(descriptor)


def writeMovieText(path, text):
	temporary = f"{path}.{uuid4().hex}.tmp"
	try:
		with open(temporary, "x", encoding="utf-8") as stream:
			stream.write(text)
			stream.flush()
			fsync(stream.fileno())
		if isfile(path):
			copystat(path, temporary)
		replace(temporary, path)
		syncMovieDirectory(path)
	finally:
		if lexists(temporary):
			unlink(temporary)


class MovieCutList:
	MAX_SIZE = 4 * 1024 * 1024
	CUTS = Struct(">QI")
	TYPE_MARK = 2
	TYPE_LAST = 3
	TYPE_SAVED_LAST = 4
	TYPE_LENGTH = 5

	@staticmethod
	def readPlaybackInfo(path):
		position = length = None
		remaining = MovieCutList.MAX_SIZE
		record = MovieCutList.CUTS
		try:
			with open(f"{path}.cuts", "rb") as stream:
				while data := stream.read(4096 * record.size):
					remaining -= len(data)
					if remaining < 0 or len(data) % record.size:
						return None, None
					for value, kind in record.iter_unpack(data):
						if kind == MovieCutList.TYPE_LAST:
							position = value
						elif kind == MovieCutList.TYPE_LENGTH:
							length = value
		except OSError:
			return None, None
		return position, length

	@staticmethod
	def readProgress(path, duration=0, resume=None):
		position, length = MovieCutList.readPlaybackInfo(path)
		if resume:
			position = resume[1] if position is None else position
			length = length or resume[2]
		length = length or duration * 90000
		return None if position is None else min(100, 100 * position // length) if length else 0

	@staticmethod
	def update(path, action="status", position=None):
		cutsPath = f"{path}.cuts"
		try:
			with open(cutsPath, "rb") as stream:
				data = stream.read(MovieCutList.MAX_SIZE + 1)
		except FileNotFoundError:
			data = b""
		if len(data) > MovieCutList.MAX_SIZE or len(data) % MovieCutList.CUTS.size:
			raise ValueError(_("The cut list is damaged; it was left unchanged."))
		entries = list(MovieCutList.CUTS.iter_unpack(data))
		lastPosition = next((x[0] for x in reversed(entries) if x[1] == MovieCutList.TYPE_LAST), None)
		length = next((x[0] for x in reversed(entries) if x[1] == MovieCutList.TYPE_LENGTH), None)
		if action == "clearMarkers":
			entries = [x for x in entries if x[1] != MovieCutList.TYPE_MARK]
			position = lastPosition
		elif action in ("status", "restoreResume"):
			if action == "restoreResume":
				position = next((x[0] for x in reversed(entries) if x[1] == MovieCutList.TYPE_SAVED_LAST), None)
				if position is None:
					raise ValueError(_("No saved playback position is available."))
			elif position is not None and position <= 0:
				raise ValueError(_("The movie duration is unknown."))
			entries = [x for x in entries if x[1] != MovieCutList.TYPE_LAST]
			if lastPosition is not None and lastPosition != position:
				entries = [x for x in entries if x[1] != MovieCutList.TYPE_SAVED_LAST] + [(lastPosition, MovieCutList.TYPE_SAVED_LAST)]
			if position is not None:
				entries.append((position, MovieCutList.TYPE_LAST))
				if action == "status" and length is None:  # Keep the watched end position as length.
					entries.append((position, MovieCutList.TYPE_LENGTH))
					length = position
		else:
			raise ValueError("Unknown cut list operation")
		newData = b"".join(MovieCutList.CUTS.pack(*x) for x in sorted(entries))
		if newData != data:  # Unchanged cut lists need no write access.
			MovieCutList.write(cutsPath, newData)
		return {"position": position, "length": length}

	@staticmethod
	def write(cutsPath, data):
		temporary = f"{cutsPath}.{uuid4().hex}.tmp"
		try:
			with open(temporary, "xb") as stream:
				stream.write(data)
				stream.flush()
				fsync(stream.fileno())
			if isfile(cutsPath):
				copystat(cutsPath, temporary)
			replace(temporary, cutsPath)
			syncMovieDirectory(cutsPath)
		except OSError as error:
			if error.errno in (EACCES, EROFS):
				raise ValueError(_("Directory '%s' not writable!") % dirname(cutsPath)) from error
			raise
		finally:
			if lexists(temporary):
				unlink(temporary)


def writeMovieStatus(path, position=None):
	return MovieCutList.update(path, position=position)


def createMovieEit(path, metadata):
	eitPath = f"{splitext(path)[0]}.eit"
	if lexists(eitPath):
		return False
	title = metadata.get("title") or splitext(basename(path))[0]
	description = metadata.get("description") or metadata.get("localDescription") or ""
	if not description:
		raise ValueError(_("No movie description is available to create an EIT file."))
	# Files often have no length or creation time before playback, so use the cuts length and file time.
	duration = int(metadata.get("duration") or int(metadata.get("runtime") or 0) * 60 or (MovieCutList.readPlaybackInfo(path)[1] or 0) // 90000)
	start = datetime.fromtimestamp(metadata.get("recordedAt") or int(getmtime(path)), timezone.utc)
	event = EITFile(eitPath, "und", 0, start, duration, title, metadata.get("tagline") or "", description)
	created = False
	try:
		with open(eitPath, "xb") as stream:
			created = True
			stream.write(event.Data.b)
			stream.flush()
			fsync(stream.fileno())
		syncMovieDirectory(eitPath)
	except FileExistsError:
		return False
	except OSError:
		if created:
			unlink(eitPath)
		raise
	return True


class MovieChangeJournal:
	LIMIT = 2048

	def __init__(self):
		self.lock = RLock()
		self.active = set()

	def read(self):
		try:
			with open(resolveFilename(SCOPE_CONFIG, "moviechanges.json"), encoding="utf-8") as stream:
				return loads(stream.read())
		except FileNotFoundError:
			return []

	def append(self, event):
		with self.lock:
			events = self.read()
			if len(events) >= self.LIMIT:
				raise ValueError(_("Too many pending movie database changes. Reconnect the database first."))
			events.append(event)
			writeMovieText(resolveFilename(SCOPE_CONFIG, "moviechanges.json"), dumps(events, ensure_ascii=False))
			self.active.add(event["id"])

	def finish(self, identifier, success):
		with self.lock:
			try:
				events = self.read()
				for event in events:
					if event["id"] == identifier:
						event["state"] = "done" if success else "pending"
				writeMovieText(resolveFilename(SCOPE_CONFIG, "moviechanges.json"), dumps(events, ensure_ascii=False))
			finally:
				self.active.discard(identifier)

	def recover(self):
		with self.lock:
			events = self.read()
			pending = []
			changed = False
			for event in events:
				if event.get("state", "done") == "done" or event["id"] in self.active:
					pending.append(event)
					continue
				action = event["action"]
				changed = True
				applied = False
				unapplied = False
				if action in ("copy", "move", "rename", "trash", "restore"):
					applied = all(isfile(target) and stat(target).st_size == size for source, target, size in event.get("files", [])) and bool(event.get("files"))
					unapplied = all(isfile(source) and stat(source).st_size == size and not lexists(target) and isdir(dirname(target)) for source, target, size in event.get("files", []))
					if applied and isfile(event["path"]):
						event["action"] = "copy"  # A completed destination is safe even after an interrupted source cleanup.
				elif action == "delete":
					applied = all(not lexists(source) and isdir(dirname(source)) for source, target, size in event.get("files", []))
					unapplied = isfile(event["path"])
				elif action == "metadata":
					metadata = MovieMetaInfo(event["path"])
					applied = metadata.lines[1:3] == [event["title"], event["description"]]
					unapplied = not applied and isfile(event["path"])
				elif action == "status":
					applied = True  # A projection cannot change the authoritative cut list or resume data.
				if applied:
					event["state"] = "done"
				if applied or not unapplied:
					pending.append(event)
			if changed:
				writeMovieText(resolveFilename(SCOPE_CONFIG, "moviechanges.json"), dumps(pending, ensure_ascii=False))
			return pending

	def acknowledge(self, identifiers, provider):
		with self.lock:
			events = self.read()
			for event in events:
				if event["id"] in identifiers and provider in event["providers"]:
					event["providers"].remove(provider)
			writeMovieText(resolveFilename(SCOPE_CONFIG, "moviechanges.json"), dumps([event for event in events if event["providers"]], ensure_ascii=False))


class MovieFileJob(Job):
	def __init__(self, name, operations, guard, providers=()):
		Job.__init__(self, name)
		self.results = []
		self.cancelled = False
		self.directoryNames = {}
		for operation in operations:
			MovieFileTask(self, operation, guard, tuple(providers))


class MovieFileTask(PythonTask):
	def __init__(self, job, operation, guard, providers):
		PythonTask.__init__(self, job, basename(operation["path"]))
		self.operation = dict(operation)
		self.guard = guard
		self.providers = providers
		self.guardError = ""
		self.byteTotal = 1
		self.byteDone = 0

	def prepare(self):
		# Enigma recording/playback state must only be read on the GUI thread.
		self.guardError = _("Operation cancelled.") if self.job.cancelled else self.guard(self.operation["path"])

	def abort(self):
		self.job.cancelled = True
		PythonTask.abort(self)

	def copyFile(self, source, target):
		created = False
		try:
			with open(source, "rb") as inputFile, open(target, "xb") as outputFile:
				created = True
				while True:
					if self.aborted:
						raise InterruptedError(_("Operation cancelled."))
					data = inputFile.read(1024 * 1024)
					if not data:
						break
					outputFile.write(data)
					self.byteDone += len(data)
					self.pos = self.end * self.byteDone // self.byteTotal
				outputFile.flush()
				fsync(outputFile.fileno())
			copystat(source, target)
		except Exception:
			if created:
				unlink(target)
			raise

	def transfer(self, bundle, target, move):
		if move and (self.operation["action"] in ("trash", "restore") or trashcanIndex.directory(bundle.path) or trashcanIndex.directory(target)):
			self.transferTrash(bundle, target)
			return
		pairs = bundle.destinations(target)
		self.byteTotal = max(1, sum(signature[2] for signature in bundle.snapshot.values()))
		self.byteDone = 0
		created = []
		try:
			for source, destination in pairs:
				if self.aborted:
					raise InterruptedError(_("Operation cancelled."))
				if move:
					try:
						link(source, destination)
						self.byteDone += bundle.snapshot[source][2]
						self.pos = self.end * self.byteDone // self.byteTotal
					except OSError as error:
						if error.errno == EEXIST:
							raise
						# Cross-filesystem moves and filesystems without hard links use a verified copy.
						if error.errno == EXDEV or not lexists(destination):
							self.copyFile(source, destination)
						else:
							raise
				else:
					self.copyFile(source, destination)
				created.append(destination)
			bundle.checkUnchanged()
			syncMovieDirectory(target)
		except Exception:
			for destination in reversed(created):
				unlink(destination)
			raise
		if move:
			# Only remove sources after every companion and the movie have reached the destination.
			for source, destination in pairs:
				try:
					unlink(source)
				except OSError:
					raise OSError(_("The complete movie is at the destination, but some source files could not be removed."))
			syncMovieDirectory(bundle.path)

	def transferTrash(self, bundle, target):
		pairs = bundle.destinations(target)
		for source, destination in pairs:
			trashcanStorage.validate(source, destination)
		bundle.checkUnchanged()
		moved = []
		try:
			for source, destination in pairs:
				if self.aborted:
					raise InterruptedError(_("Operation cancelled."))
				trashcanStorage.validate(source, destination)
				if bundle.signature(source) != bundle.snapshot[source]:
					raise ValueError(_("The recording changed while the operation was running."))
				try:
					trashcanStorage.move(source, destination)
				except OSError:
					# An NFS server can complete a rename before reporting a transport error.
					if lexists(source) or not lexists(destination) or bundle.signature(destination) != bundle.snapshot[source]:
						raise
				moved.append((source, destination))
				self.pos = self.end * len(moved) // len(pairs)
			syncMovieDirectory(target)
			syncMovieDirectory(bundle.path)
		except (OSError, ValueError) as error:
			remaining = []
			for source, destination in reversed(moved):
				try:
					trashcanStorage.validate(destination, source)
					if bundle.signature(destination) != bundle.snapshot[source]:
						raise ValueError(_("The destination changed during the operation."))
					trashcanStorage.move(destination, source)
				except (OSError, ValueError):
					remaining.append(destination)
			if remaining:
				# TRANSLATORS: %s is a comma separated list of file paths.
				raise OSError(_("The operation failed. Some files remain at the destination: %s") % ", ".join(remaining)) from error
			raise

	def work(self):
		result = dict(self.operation)
		event = None
		trashTarget = None
		try:
			if self.aborted:
				raise InterruptedError(_("Operation cancelled."))
			if self.guardError:
				raise ValueError(self.guardError)
			folder = dirname(self.operation["path"])
			if folder not in self.job.directoryNames:
				self.job.directoryNames[folder] = listdir(folder)
			action = self.operation["action"]
			if action == "metadata":
				for field in ("title", "description"):
					self.operation[field] = self.operation[field].replace("\r", " ").replace("\n", " ")
			bundle = MovieFileBundle(self.operation["path"], self.job.directoryNames[folder], allowShared=action in ("status", "metadata", "markers", "eit"), allowDirectory=action in ("trash", "restore"))
			for path, expected in self.operation.get("expected", {}).items():
				actual = bundle.signature(path) if lexists(path) and not islink(path) else None
				if actual != expected or islink(path):
					raise ValueError(_("The movie or its playback position changed since the maintenance scan. Scan again."))
			if action == "trash":
				trash = createTrashcan(dirname(bundle.path) if bundle.isDirectory else bundle.path)
				if not trash:
					raise ValueError(_("Cannot create a trashcan on this mounted filesystem. No files were deleted."))
				self.operation["target"] = result["target"] = join(trash, basename(bundle.path))
			if action == "restore":
				target = trashcanIndex.get(bundle.path)
				if not target:
					raise ValueError(_("The original location is unknown. Use Move to select a destination."))
				self.operation["target"] = target
				result["target"] = target
			if action in ("trash", "restore"):
				trashcanStorage.validate(bundle.path, self.operation["target"])
			if self.providers and not bundle.isDirectory and action not in ("eit", "markers"):
				pairs = bundle.destinations(self.operation["target"]) if "target" in self.operation else [(path, "") for path in bundle.files]
				event = dict(self.operation, id=uuid4().hex, providers=list(self.providers), timestamp=int(time()), state="pending", files=[(source, target, bundle.snapshot[source][2]) for source, target in pairs])
				movieChangeJournal.append(event)  # Persist intent before touching recording data.
			if action in ("copy", "move", "rename", "trash", "restore"):
				target = self.operation["target"]
				bundle.destinations(target)
				if trashcanIndex.directory(target):
					# Persist the destination's origin before moving any data into the trash.
					trashcanIndex.add(target, trashcanIndex.get(bundle.path) or bundle.path)
					trashTarget = target
				self.transfer(bundle, self.operation["target"], action != "copy")
			elif action == "delete":
				bundle.checkUnchanged()
				for path in bundle.files:
					unlink(path)
				syncMovieDirectory(bundle.path)
			elif action == "status":
				result["resetResume"] = self.operation.get("position") is None  # The local resume point is cleared even if the cut list can't be written.
				result.update(writeMovieStatus(bundle.path, self.operation.get("position")))
			elif action == "markers":
				result.update(MovieCutList.update(bundle.path, self.operation["mode"]))
			elif action == "eit":
				result["created"] = createMovieEit(bundle.path, self.operation["metadata"])
			elif action == "metadata":
				metadata = MovieMetaInfo(bundle.path)
				bundle.checkUnchanged()
				values = {iDVBMetaFile.idName: self.operation["title"], iDVBMetaFile.idDescription: self.operation["description"]}
				writeMovieText(f"{bundle.path}.meta", metadata.update(values, self.operation.get("service", "")))
			else:
				raise ValueError("Unknown movie file operation")
			result["success"] = True
		except (OSError, ValueError) as error:
			result.update(success=False, error=str(error))
		finally:
			removed = [x for x in (self.operation["path"], trashTarget) if x and not lexists(x)]
			try:
				trashcanIndex.discard(removed)
			except (OSError, ValueError) as error:
				result["warning"] = str(error)
			if event is not None:
				try:
					movieChangeJournal.finish(event["id"], bool(result.get("success")))
				except (OSError, ValueError) as error:
					result["warning"] = str(error)
		self.job.results.append(result)
		self.pos = self.end
		return None


movieChangeJournal = MovieChangeJournal()
