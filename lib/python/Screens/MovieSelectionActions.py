from functools import partial
from os import unlink
from os.path import basename, dirname, getmtime, isdir, isfile, join, lexists, normpath, splitext
from random import shuffle
from re import sub
from time import monotonic, time
from twisted.internet import reactor
from twisted.internet.threads import deferToThreadPool

from enigma import eServiceReference, iServiceInformation

from Components.ActionMap import HelpableActionMap
from Components.config import ConfigText, ConfigYesNo, config, getConfigListEntry
from Components.FileList import AUDIO_EXTENSIONS, DVD_EXTENSIONS, MOVIE_EXTENSIONS
from Components.MovieLibrary import MovieLibraryClient, movieLibrary
from Components.MovieListSettings import movieListSettings
from Components.PluginComponent import plugins
from Components.SystemInfo import BoxInfo
from Components.Task import job_manager
from Components.Sources.StaticText import StaticText
from Plugins.Plugin import PluginDescriptor
from Screens.ChoiceBox import ChoiceBox
from Screens.LocationBox import MovieLocationBox, PlaylistLocationBox
from Screens.MessageBox import MessageBox
from Screens.MovieLibrary import MovieFolderView
from Screens.Setup import Setup
from Screens.TagEditor import TagEditor
from Screens.VirtualKeyBoard import VirtualKeyBoard
from Tools.MovieFileOperations import MOVIE_LOCK_FILE, MovieFileJob, hasLockedMovieFolder, isMovieFolderLocked
from Tools.MovieMaintenance import MovieCatalogueJob, MovieMaintenanceJob, MovieOrphanJob, movieMaintenanceState
from Tools.MoviePlaylist import moviePlayQueue, readMoviePlaylist, writeMoviePlaylist
from Tools.Notifications import showError, showInfo
from Tools.Trashcan import TRASHCAN


def runningRecordTimer(session, path):
	def isRecording(timer):
		recording = normpath(getattr(timer, "Filename", "") or "")
		return timer.isRunning() and not timer.justplay and (recording in (base, path) or recording.startswith(join(path, "")))

	path = normpath(path)
	base = splitext(path)[0]
	return next((x for x in session.nav.RecordTimer.timer_list if isRecording(x)), None)


def movieOperationGuard(session, path):
	path = normpath(path)
	playing = session.nav.getCurrentlyPlayingServiceReference()
	if playing is not None and (normpath(playing.getPath()) == path or normpath(playing.getPath()).startswith(join(path, ""))):
		return _("Stop playback or preview before changing this movie.")
	if runningRecordTimer(session, path) is not None:
		return _("The movie is currently being recorded.")
	return ""


def updateMovieResumePoints(results):
	MovieFolderView.updateCollections(results)
	# InfoBarGenerics imports MovieSelection; resolve its live cache only after startup.
	from Screens import InfoBarGenerics
	changed = False
	for result in results:
		if not result.get("success") and not result.get("resetResume"):
			continue
		oldReference = result.get("reference")
		if not oldReference:
			continue
		action = result["action"]
		if action in ("move", "rename", "trash", "restore", "copy"):
			entry = InfoBarGenerics.resumePointCache.get(oldReference)
			if entry is not None:
				newReference = eServiceReference(oldReference)
				newReference.setPath(result["target"])
				InfoBarGenerics.resumePointCache[newReference.toString()] = list(entry)
				if action != "copy":
					del InfoBarGenerics.resumePointCache[oldReference]
				changed = True
		elif action in ("status", "markers") and result.get("position") is not None:
			previous = InfoBarGenerics.resumePointCache.get(oldReference)
			length = result.get("length") or (previous[2] if previous else None)
			if action == "status" and result.get("position"):
				length = length or result["position"]
			InfoBarGenerics.resumePointCache[oldReference] = [int(time()), result["position"], length]
			changed = True
		elif action in ("delete", "status", "markers"):
			if oldReference in InfoBarGenerics.resumePointCache:
				del InfoBarGenerics.resumePointCache[oldReference]
				changed = True
	if changed:
		InfoBarGenerics.saveResumePoints()


class MovieMetadataEditor(Setup):
	def __init__(self, session, title, description):
		self.movieTitle = ConfigText(default=title, fixed_size=False)
		self.movieDescription = ConfigText(default=description, fixed_size=False)
		Setup.__init__(self, session, setup="")
		self.setImage("MovieSelection", "setup")
		self.setTitle(_("Edit recording information"))

	def createSetup(self):
		self["config"].list = [getConfigListEntry(_("Title"), self.movieTitle), getConfigListEntry(_("Description"), self.movieDescription)]

	def keySave(self):
		if self.movieTitle.value.strip():
			self.close((self.movieTitle.value.strip(), self.movieDescription.value))
		else:
			self.session.open(MessageBox, _("Enter a movie title."), type=MessageBox.TYPE_ERROR)


class MovieMaintenanceReview(Setup):
	def __init__(self, session, candidates):
		self.candidates = [(candidate, ConfigYesNo(default=False)) for candidate in candidates]
		Setup.__init__(self, session, setup="")
		self.setImage("MovieSelection", "setup")
		self.setTitle(_("Select maintenance candidates"))
		self["key_green"].setText(_("Continue"))

	def createSetup(self):
		self["config"].list = [getConfigListEntry(basename(candidate["path"]), selected, candidate["path"]) for candidate, selected in self.candidates]

	def keySave(self):
		self.close([candidate for candidate, selected in self.candidates if selected.value])


class MoviePlayerFileActions:
	def __init__(self, screen):
		self.screen = screen
		self.pending = False
		screen.onClose.append(self.close)

	def close(self):
		self.screen = None

	def delete(self, answer):
		if self.pending or self.screen is None:
			return
		service = self.screen.session.nav.getCurrentlyPlayingServiceOrGroup()
		if service is None or not service.getPath().startswith("/"):
			self.screen.is_closing = False
			self.screen.session.open(MessageBox, _("This service is not a local movie file."), type=MessageBox.TYPE_ERROR)
			return
		operation = {"action": "delete", "path": service.getPath(), "reference": service.toString()}
		trash = config.usage.movielist_trashcan.value and TRASHCAN not in normpath(service.getPath()).split("/")
		if trash:
			operation["action"] = "trash"
		returnToList = answer.startswith("deleteandmovielist")
		if answer.endswith("confirmed") or trash and not config.usage.movielistTrashcanConfirm.value:
			self.confirmed(operation, returnToList, True)
		else:
			message = (_("Move '%s' and its companion files to the trashcan?") if trash else _("Permanently delete '%s' and its companion files?")) % basename(service.getPath())
			self.screen.session.openWithCallback(partial(self.confirmed, operation, returnToList), MessageBox, message, type=MessageBox.TYPE_YESNO, default=False)

	def confirmed(self, operation, returnToList, confirmed):
		if self.screen is None:
			return
		if not confirmed:
			self.screen.is_closing = False
			return
		self.pending = True
		session = self.screen.session
		current = session.nav.getCurrentlyPlayingServiceOrGroup()
		if current is None or current.toString() != operation["reference"]:
			self.pending = False
			self.screen.is_closing = False
			self.screen.session.open(MessageBox, _("Playback changed. Select the movie again before deleting it."), type=MessageBox.TYPE_INFO)
			return
		session.nav.stopService()
		providers = [name for name, (priority, provider) in movieLibrary.providers.items() if "changes" in getattr(provider, "capabilities", ())]
		job = MovieFileJob(_("Movie file operations"), [operation], partial(movieOperationGuard, session), providers)
		job_manager.AddJob(job, onSuccess=partial(self.finished, returnToList))

	def finished(self, returnToList, job):
		self.pending = False
		paths = movieMaintenanceState.applyChanges(job.results)
		movieListSettings.updateNewCounts()
		updateMovieResumePoints(job.results)
		if paths:
			movieLibrary.invalidate(paths)
		movieLibrary.synchronizeChanges()
		result = job.results[0]
		if self.screen is not None:
			if result.get("success"):
				if returnToList and self.screen.fromMovieSelection:
					self.screen.movielistAgain()
				else:
					self.screen.close()
			else:
				self.screen.is_closing = False
		if not result.get("success") or result.get("warning"):
			showError(result.get("error") or result.get("warning"), timeout=10)


class MovieSelectionActions:
	def __init__(self, screen):
		self.screen = screen
		self.client = MovieLibraryClient()
		self.seriesPending = []
		self.seriesProposals = []
		self.seriesSkipped = 0
		self.eitPending = []
		self.eitOperations = []
		self.eitAttempted = set()
		self.screenStyle = None
		self.widgetStyle = None
		self.sortType = None
		self.librarySort = None
		self.markDirection = "down"
		moviePlayQueue.configure()
		screen["temporaryMovieActions"] = HelpableActionMap(screen, ["MovieSelectionActions"], {
			"temporaryMovieView": (self.temporaryView, _("Select view and sorting for this movie list"))
		}, prio=-2)
		screen["MovieSelectionStatus"] = StaticText()
		screen.onClose.append(self.close)

	def close(self):
		self.client.close()
		self.screen = None

	def selectedItems(self):
		if self.screen is None:
			return []
		if not getattr(self.screen, "physical", True):
			return []
		movieList = self.screen.list
		if movieList.markedPaths:
			return [item for item in movieList.list if self.isMediaItem(item) and item[0].getPath() in movieList.markedPaths]
		item = self.screen.getCurrentSelection()
		return [item] if self.isMediaItem(item) else []

	def isMediaItem(self, item):
		return item is not None and not item[0].flags & eServiceReference.mustDescent and splitext(item[0].getPath())[1].lower() in MOVIE_EXTENSIONS | AUDIO_EXTENSIONS | DVD_EXTENSIONS

	def updateMarks(self):
		count = len(self.screen.list.markedPaths)
		selectionStatus = self.screen["MovieSelectionStatus"]
		selectionStatus.text = ngettext("%d movie selected", "%d movies selected", count) % count if count else ""
		self.screen.list.l.invalidate()
		if not selectionStatus.downstream_elements:
			self.screen.showActionFeedback(selectionStatus.text)

	def contextMenu(self):
		# Returns (title, entries) with entries as (text, key, action); a list action opens a submenu.
		def movieTitle(item):
			return movieList.movieMetadata.get(item[0].getPath(), {}).get("title") or (item[1].getName(item[0]) if item[1] is not None else basename(normpath(item[0].getPath())))

		def addGroup(label, key, entries):
			# Keys follow the full list, so a hidden entry does not shift the others; destructive entries never get a direct key.
			keys = iter("1234567890")
			entries = [x for x in [(text, "bullet" if danger else next(keys, "bullet"), action) for text, action, danger in entries] if x[2]]
			if entries:
				menu.append((f"{label}...", key, entries))

		screen = self.screen
		library = screen.libraryActive
		movieList = screen.list
		marks = movieList.markedPaths
		physical = getattr(screen, "physical", True)
		current = screen.getCurrentSelection()
		path = current[0].getPath() if current else ""
		currentMedia = physical and self.isMediaItem(current)
		targets = self.selectedItems()
		services = tuple(x[0] for x in targets)
		count = len(targets)
		single = count == 1
		# Keep file actions for images without making them markable movies.
		localItem = not library and not marks and current is not None and current[1] is not None and path.startswith("/")
		folder = localItem and bool(current[0].flags & eServiceReference.mustDescent)
		trashcan = config.usage.movielist_trashcan.value
		inTrash = TRASHCAN in normpath(services[0].getPath() if targets else path).split("/") if targets or localItem else False
		trashFolder = folder and trashcan and basename(normpath(path)) == TRASHCAN
		deleteLabel = _("Move to trashcan") if trashcan and not inTrash else _("Delete permanently")
		if marks:
			title = movieTitle(targets[0]) if single else ngettext("%d movie selected", "%d movies selected", count) % count
		elif current is not None and current[1] is not None:
			title = movieTitle(current)
		else:
			title = screen.getTitle()
		menu = [(_("Settings"), "menu", screen.configure)]
		if marks:
			menu.append((_("Play selected movies"), "bullet", self.playSelected))
		if library and not physical and current is not None:
			menu.append((_("Open selected movie or series"), "bullet", screen.libraryView.openItem))
		if inTrash and not trashFolder and (targets or folder):
			menu.append((_("Restore to original location"), "bullet", self.restore))
		if targets:
			edit = [
				(_("Edit title and description"), single and self.edit, False),
				(_("Rename movie file and companion files"), single and self.rename, False),
				(_("Preview series filenames"), movieLibrary.getProvider() is not None and self.renameSeries, False),
				(_("Edit Tags"), single and self.editTags, False),
				(_("Start offline decode"), single and BoxInfo.getItem("CanOfflineDecode") and partial(screen.do_decode, targets[0]), False)
			]
			addGroup(_("Edit"), "3", edit)
			addGroup(_("Playback status and markers"), "4", [
				(_("Mark as watched"), partial(self.setWatched, True), False),
				(_("Mark as unwatched and reset position"), partial(self.setWatched, False), False),
				(_("Restore previous playback position"), partial(self.markers, "restoreResume", _("Restore previous playback position")), False),
				(_("Remove chapter markers"), partial(self.markers, "clearMarkers", _("Remove chapter markers")), False)
			])
			menu.extend(((f"{_("Move")}...", "5", partial(self.transfer, "move")), (f"{_("Copy")}...", "6", partial(self.transfer, "copy")), (deleteLabel, "bullet", self.delete)))
			extensions = [(action["label"], partial(action["callback"], screen.session, services), False) for name, action in sorted(movieLibrary.actions.items()) if action["multiple"] or single]
			# Classic plugins only get one service, so offer them only when the target is the cursor row.
			if single and currentMedia and services[0].getPath() == path:
				extensions.extend((plugin.description, partial(plugin, screen.session, services[0]), False) for plugin in plugins.getPlugins(PluginDescriptor.WHERE_MOVIELIST))
			addGroup(_("Extensions"), "bullet", extensions)
		elif localItem and not trashFolder:
			menu.extend(((_("Rename folder") if folder else _("Rename"), "3", screen.do_rename), (f"{_("Move")}...", "5", screen.do_move), (f"{_("Copy")}...", "6", screen.do_copy), (deleteLabel, "bullet", screen.do_delete)))
		queued = len(moviePlayQueue.items)
		addGroup(_("Play queue / playlists"), "7", [
			(_("Add selected movies to the play queue"), targets and self.queueAdd, False),
			(ngettext("Edit play queue (%d movie)", "Edit play queue (%d movies)", queued) % queued, self.queueEdit, False),
			(_("Play queue"), queued and self.queuePlay, False),
			(_("Load playlist"), partial(self.queueFile, False), False),
			(_("Save queue as M3U playlist"), queued and partial(self.queueFile, True), False),
			(_("Play all in random order"), physical and self.playShuffled, False),
			(_("Clear play queue"), queued and self.queueClear, True)
		])
		if trashFolder:  # Kept below the first entry, so it never gets the initial focus.
			menu.append((_("Permanently remove all deleted items"), "bullet", screen.purgeAll))
		provider = movieLibrary.providers.get(movieLibrary.getProvider(), (0, None))[1]
		view = [
			(f"{_("View")}...", (library or "browse" in getattr(provider, "capabilities", ())) and screen.selectMovieView, False),
			(_("Screen layout for this list"), partial(self.temporaryStyle, "screenStyle"), False),
			(_("List or grid style for this list"), partial(self.temporaryStyle, "widgetStyle"), False),
			(_("Sort this movie list"), self.temporarySort, False),
			(_("Save sorting for this folder") if config.movielist.settings_per_directory.value else _("Change sorting for all folders"), not library and screen.selectSortby, False),
			(_("Toggle series grouping for this folder"), not library and config.movielist.virtualGrouping.value != "off" and not screen.folderView.active and screen.folderView.toggleGrouping, False),
			(_("Use configured defaults"), any(x is not None for x in (self.screenStyle, self.widgetStyle, self.sortType, self.librarySort)) and self.resetTemporaryView, False),
			(_("Reload view"), screen.libraryView.load, False) if library else (_("Refresh movie folder"), screen.refreshMovieFolder, False)
		]
		addGroup(_("Design"), "info", view)
		folderList = not library and not screen.folderView.active and TRASHCAN not in normpath(screen.current_ref.getPath()).split("/")
		addGroup(_("Folders and collections") if library else _("Folders and bookmarks"), "8", [
			(_("Create Directory"), folderList and screen.do_createdir, False),
			(_("Remove Bookmark") if folderList and screen.exist_bookmark() else _("Add Bookmark"), folderList and screen.do_addbookmark, False),
			(_("Hide this folder"), folderList and folder and not trashFolder and self.hideFolder, False),
			(_("Hidden folders"), self.hiddenFolders, False),
			(_("Virtual collections"), screen.folderView.collections, False),
			(_("Device mounts"), not library and screen.showDeviceMounts, False),
			(_("Network mounts"), not library and screen.showNetworkMounts, False),
			(_("Lock or unlock this folder"), folderList and folder and not trashFolder and self.lockFolder, False)
		])
		addGroup(_("Movie maintenance"), "9", [
			(ngettext("Create missing EIT file for %d movie", "Create missing EIT files for %d movies", count) % count, targets and config.movielist.eitMode.value != "off" and self.createEit, False),
			(_("Review last maintenance scan"), movieMaintenanceState.scan is not None and self.reviewMaintenance, False),
			(_("Update latest recordings"), self.scanCatalogue, False),
			(_("Update folder statistics"), partial(self.maintenance, "statistics"), False),
			(_("Find orphaned movie companion files"), partial(self.maintenance, "orphans"), False),
			(_("Find old watched movies"), partial(self.maintenance, "watched"), False)
		])
		if currentMedia:
			menu.append((_("Unmark movie") if path in marks else _("Mark movie"), "1", self.toggleMark))
		markable = sum(1 for x in movieList.list if self.isMediaItem(x)) if physical else 0
		if markable > len(marks):
			menu.append((_("Select all movies on this page") if library else _("Select all movies in this list"), "2", self.markAll))
		if marks:
			menu.append((_("Clear movie selection"), "bullet", self.clearMarks))
		return title, menu

	def hideFolder(self):
		item = self.screen.getCurrentSelection()
		if item is not None and item[1] is not None and item[0].flags & eServiceReference.mustDescent:
			path = normpath(item[0].getPath())
			if path != "/":
				if len(config.movielist.hiddenFolders.value) >= 256:
					self.screen.session.open(MessageBox, _("Up to 256 folders can be hidden."), type=MessageBox.TYPE_INFO)
					return
				config.movielist.hiddenFolders.value = sorted(set(config.movielist.hiddenFolders.value) | {path})
				config.movielist.hiddenFolders.save()
				self.screen.reloadList()

	def lockFolder(self):
		def changeLock(answer):
			if answer:
				try:
					if locked:
						unlink(lockFile)
					else:
						with open(lockFile, "x"):
							pass
					movieMaintenanceState.invalidate((path,))
					movieMaintenanceState.catalogueReady = False
					if self.screen is not None:
						self.screen.showActionFeedback(_("Folder unlocked") if locked else _("Folder locked"))
				except OSError as error:
					showError(str(error), timeout=10)

		item = self.screen.getCurrentSelection()
		if item is not None and item[1] is not None and item[0].flags & eServiceReference.mustDescent:
			path = normpath(item[0].getPath())
			lockFile = join(path, MOVIE_LOCK_FILE)
			locked = lexists(lockFile)
			if not locked and isMovieFolderLocked(path):
				self.screen.session.open(MessageBox, _("This folder is locked by a parent folder."), type=MessageBox.TYPE_INFO)
			else:
				message = _("Unlock the folder '%s'?") if locked else _("Lock the folder '%s' and its subfolders? Movies in it can no longer be deleted, moved, renamed or edited.")
				self.screen.session.openWithCallback(changeLock, MessageBox, message % basename(path), type=MessageBox.TYPE_YESNO)

	def checkFolderLock(self, path, callback):
		def findLock():
			return isMovieFolderLocked(path) or hasLockedMovieFolder(path)

		def lockChecked(result):
			if self.screen is not None:
				if result is False:
					callback()
				else:
					message = _("This directory is locked for movie file changes.") if result is True else result.getErrorMessage()
					self.screen.session.open(MessageBox, message, type=MessageBox.TYPE_INFO if result is True else MessageBox.TYPE_ERROR)

		# Reading a large network folder must not block the GUI.
		deferToThreadPool(reactor, movieLibrary.getPool(), findLock).addBoth(lockChecked)

	def hiddenFolders(self):
		def unhideFolder(choice):
			if choice and choice[1] is not None:
				config.movielist.hiddenFolders.value = [path for path in config.movielist.hiddenFolders.value if path != choice[1]]
				config.movielist.hiddenFolders.save()
				self.screen.reloadList()

		choices = [(path, path) for path in config.movielist.hiddenFolders.value]
		self.screen.session.openWithCallback(unhideFolder, ChoiceBox, text=_("Select a folder to show again. This does not change database scan paths."), choiceList=choices or [(_("No hidden folders"), None)], windowTitle=_("Hidden folders"))

	def toggleMark(self):
		item = self.screen.getCurrentSelection()
		if getattr(self.screen, "physical", True) and self.isMediaItem(item):
			path = item[0].getPath()
			marks = self.screen.list.markedPaths
			if path in marks:
				marks.remove(path)
			else:
				marks.add(path)
			self.screen.list.invalidateMoviePaths((path,))
			self.updateMarks()
			mode = config.movielist.markAdvance.value
			if mode != "stay":
				movieList = self.screen.list
				start = movieList.getCurrentIndex()
				direction = self.markDirection if mode == "direction" else "down"
				for attempt in range(len(movieList.list)):
					previous = movieList.getCurrentIndex()
					# MovieList already handles one-entry movement in lists and grids.
					movieList.moveUp() if direction == "up" else movieList.moveDown()
					index = movieList.getCurrentIndex()
					if self.isMediaItem(self.screen.getCurrentSelection()):
						break
					if index in (start, previous):
						movieList.moveToIndex(start)
						break

	def markAll(self):
		self.screen.list.markedPaths = {item[0].getPath() for item in self.screen.list.list if self.isMediaItem(item)}
		self.screen.list.invalidateMoviePaths(self.screen.list.markedPaths)
		self.updateMarks()

	def clearMarks(self):
		paths = self.screen.list.markedPaths
		self.screen.list.markedPaths = set()
		self.screen.list.invalidateMoviePaths(paths)
		self.updateMarks()

	def operations(self, action):
		return [{"action": action, "path": item[0].getPath(), "reference": item[0].toString()} for item in self.selectedItems()]

	def temporaryView(self):
		choices = [(_("Files or database"), self.screen.selectMovieView), (_("Screen layout for this list"), partial(self.temporaryStyle, "screenStyle")), (_("List or grid style for this list"), partial(self.temporaryStyle, "widgetStyle")), (_("Sort by"), self.temporarySort), (_("Use configured defaults"), self.resetTemporaryView)]
		self.screen.session.openWithCallback(lambda choice: choice[1]() if choice else None, ChoiceBox, title=_("View for this movie list only"), list=choices)

	def temporaryStyle(self, name):
		def temporaryStyleSelected(choice):
			if choice:
				setattr(self, name, choice[1])
				self.screen.setMovieView(self.screen.libraryActive, force=True)

		setting = getattr(config.movielist, name)
		choices = [(setting.description[x], x) for x in setting.choices]
		self.screen.session.openWithCallback(temporaryStyleSelected, ChoiceBox, title=_("View for this movie list only"), list=choices)

	def temporarySort(self):
		def temporarySortSelected(choice):
			if choice:
				self.sortType = int(choice[1])
				self.screen.reloadList()

		def librarySortSelected(choice):
			if choice:
				self.librarySort = choice[1]
				self.screen.libraryView.parameters["page"] = 1
				self.screen.reloadList()

		if self.screen.libraryActive:
			setting = config.movielist.libraryEpisodeSort if self.screen.libraryView.parameters.get("id") else config.movielist.librarySort
			choices = [(setting.description[x], x) for x in setting.choices]
			self.screen.session.openWithCallback(librarySortSelected, ChoiceBox, title=_("Sort this movie list"), list=choices)
			return
		# MovieSelection imports these actions; obtain its existing sort choices after startup.
		from Screens.MovieSelection import l_moviesort
		choices = [(x[1], x[0]) for x in l_moviesort]
		self.screen.session.openWithCallback(temporarySortSelected, ChoiceBox, title=_("Sort this movie list"), list=choices)

	def resetTemporaryView(self):
		self.screenStyle = self.widgetStyle = self.sortType = self.librarySort = None
		self.screen.setMovieView(self.screen.libraryActive, force=True)

	def playSelected(self):
		services = [x[0] for x in self.selectedItems()]
		if services:
			if any(splitext(x.getPath())[1].lower() in DVD_EXTENSIONS for x in services):
				self.screen.session.open(MessageBox, _("Open DVD images individually with the DVD player."), type=MessageBox.TYPE_INFO)
			else:
				self.clearMarks()
				self.playServices(services)

	def playShuffled(self):
		# DVD images need the DVD player and cannot be part of a playlist.
		services = [x[0] for x in self.screen.list.list if self.isMediaItem(x) and splitext(x[0].getPath())[1].lower() not in DVD_EXTENSIONS]
		if services:
			shuffle(services)
			self.playServices(services)
		else:
			self.screen.session.open(MessageBox, _("There are no movies to play in this list."), type=MessageBox.TYPE_INFO)

	def playServices(self, services, index=0):
		# Library playback goes through the library view, so STOP returns to the same page.
		if self.screen.libraryActive:
			self.screen.libraryView.playServices(services, index)
		else:
			self.screen.playServices(services, index)

	def markers(self, mode, label):
		operations = [dict(x, mode=mode) for x in self.operations("markers")]
		if operations:
			# TRANSLATORS: %(action)s is the name of the menu action and %(count)d the number of selected movies.
			message = ngettext("Apply '%(action)s' to %(count)d selected movie?", "Apply '%(action)s' to %(count)d selected movies?", len(operations)) % {"action": label, "count": len(operations)}
			if mode == "clearMarkers":
				message = f"{message}\n{_("Cuts and the resume position are kept.")}"
			self.screen.session.openWithCallback(lambda confirmed: self.run(operations) if confirmed else None, MessageBox, message, type=MessageBox.TYPE_YESNO, default=False)

	def createEit(self):
		self.eitPending = []
		self.eitOperations = []
		for service, info, *data in self.selectedItems():
			metadata = dict(self.screen.list.movieMetadata.get(service.getPath(), {}))
			if info is not None:
				name = info.getName(service)
				metadata.setdefault("title", splitext(name)[0] if name == basename(service.getPath()) else name)  # Files without metadata return their filename.
				event = info.getEvent(service)
				if not metadata.get("description"):
					metadata["description"] = event.getExtendedDescription() if event else info.getInfoString(service, iServiceInformation.sDescription)
				metadata.setdefault("duration", max(0, info.getLength(service)))
				metadata.setdefault("recordedAt", max(0, info.getInfo(service, iServiceInformation.sTimeCreate)))
			self.eitPending.append({"action": "eit", "path": service.getPath(), "reference": service.toString(), "metadata": metadata})
		self.loadEitBatch()

	def loadEitBatch(self):
		def eitLoaded(batch, result):
			for operation in batch:
				operation["metadata"].update({x: value for x, value in result.get("items", {}).get(operation["path"], {}).items() if value})
			self.eitOperations.extend(batch)
			self.loadEitBatch()

		if self.screen is None:
			return
		if self.eitPending:
			batch = self.eitPending[:64]
			del self.eitPending[:64]
			self.client.request("details", {"paths": [x["path"] for x in batch]}, partial(eitLoaded, batch))
		else:
			self.run(self.eitOperations)

	def createSelectedEit(self, path, metadata):
		if path in self.eitAttempted or not (metadata.get("description") or metadata.get("localDescription")):
			return
		self.eitAttempted.add(path)
		operation = {"action": "eit", "path": path, "metadata": dict(metadata)}
		job = MovieFileJob(_("Create missing EIT file"), [operation], partial(movieOperationGuard, self.screen.session))
		job_manager.AddJob(job)

	def transfer(self, action):
		def transferDestination(destination):
			if destination:
				for operation in operations:
					operation["target"] = join(destination, basename(operation["path"]))
				self.run(operations)

		operations = self.operations(action)
		if operations:
			self.screen.selectMovieLocation(ngettext("Select destination for %d movie", "Select destination for %d movies", len(operations)) % len(operations), transferDestination, autoAdd=False)

	def delete(self):
		def recordingChoice(choice):
			def deleteWhenReady():
				if self.screen is None:
					return
				try:
					waiting = any(runningRecordTimer(self.screen.session, x) is not None or time() - getmtime(x) < 5 for x in timers)
				except OSError as error:
					self.screen.session.open(MessageBox, str(error), type=MessageBox.TYPE_ERROR)
					return
				if waiting:
					if monotonic() >= deadline:
						self.screen.session.open(MessageBox, _("The movie file is still being written. Try again later."), type=MessageBox.TYPE_ERROR)
					else:
						reactor.callLater(1, deleteWhenReady)
				else:
					self.confirmDelete(operations, ask=False)

			if self.screen is None:
				return
			action = choice and choice[1]
			if action == "stop":
				for timer in set(timers.values()):
					self.screen.stopTimer(timer)
				deadline = monotonic() + 30  # Wait until MovieFileBundle accepts the stopped recording.
				self.screen.showActionFeedback(_("Waiting for recording to stop..."))
				deleteWhenReady()
			elif action == "skip":
				self.confirmDelete([x for x in operations if x["path"] not in timers], ask=False)

		operations = self.operations("delete")
		if not operations:
			return
		inTrash = [TRASHCAN in normpath(x["path"]).split("/") for x in operations]
		if any(inTrash) and not all(inTrash):
			self.screen.session.open(MessageBox, _("Select movies inside or outside the trashcan separately."), type=MessageBox.TYPE_INFO)
			return
		timers = {x["path"]: timer for x in operations if (timer := runningRecordTimer(self.screen.session, x["path"])) is not None}
		if timers:
			choices = [(_("Cancel"), None), (_("Stop recording and delete"), "stop")]
			if len(timers) < len(operations):
				choices.append((_("Delete only movies not being recorded"), "skip"))
			count = len(timers)
			total = len(operations)
			# TRANSLATORS: %(count)d is the number of movies being recorded and %(total)d the number of selected movies.
			message = _("The selected movie is being recorded.") if total == 1 else ngettext("%(count)d of %(total)d selected movies is being recorded.", "%(count)d of %(total)d selected movies are being recorded.", count) % {"count": count, "total": total}
			self.screen.session.openWithCallback(recordingChoice, ChoiceBox, title=f"{_("Recording in progress!")}\n{message}", list=choices)
		else:
			self.confirmDelete(operations)

	def confirmDelete(self, operations, ask=True):
		trash = config.usage.movielist_trashcan.value and TRASHCAN not in normpath(operations[0]["path"]).split("/")
		if trash:
			for operation in operations:
				operation["action"] = "trash"
			if not ask or not config.usage.movielistTrashcanConfirm.value:
				self.run(operations)
				return
		count = len(operations)
		message = (ngettext("Move %d selected movie and its companion files to the trashcan?", "Move %d selected movies and their companion files to the trashcan?", count) if trash else ngettext("Permanently delete %d selected movie and its companion files?", "Permanently delete %d selected movies and their companion files?", count)) % count
		self.screen.session.openWithCallback(lambda confirmed: self.run(operations) if confirmed else None, MessageBox, message, type=MessageBox.TYPE_YESNO, default=False)

	def setWatched(self, watched):
		operations = self.operations("status")
		items = self.selectedItems()
		for operation, item in zip(operations, items):
			if watched:
				length = item[1].getLength(item[0]) if item[1] is not None else 0
				if length <= 0:
					length = self.screen.list.movieMetadata.get(operation["path"], {}).get("duration", 0)
				operation["position"] = max(0, length) * 90000
		self.run(operations)

	def restore(self):
		item = self.screen.getCurrentSelection()
		if not self.screen.list.markedPaths and item and item[1] is not None and item[0].flags & eServiceReference.mustDescent:
			self.run([{"action": "restore", "path": normpath(item[0].getPath()), "reference": item[0].toString()}])
		else:
			self.run(self.operations("restore"))

	def edit(self):
		def edited(values=None):
			if values:
				operation.update(title=values[0], description=values[1])
				self.run([operation])

		items = self.selectedItems()
		if len(items) != 1:
			self.screen.session.open(MessageBox, _("Select one movie to edit its information."), type=MessageBox.TYPE_INFO)
			return
		service, info = items[0][:2]
		title = info.getName(service) if info is not None else basename(service.getPath())
		description = info.getInfoString(service, iServiceInformation.sDescription) if info is not None else ""
		operation = dict(self.operations("metadata")[0], service=service.toString())
		self.screen.session.openWithCallback(edited, MovieMetadataEditor, title, description)

	def rename(self):
		def renamed(name):
			if name is None:
				return
			if not name.strip() or name in (".", "..") or any(character in name for character in ("/", "\\", "\0", "\n", "\r")):
				self.screen.session.open(MessageBox, _("Invalid filename."), type=MessageBox.TYPE_ERROR)
				return
			operation["target"] = join(dirname(operation["path"]), f"{name.strip()}{splitext(operation['path'])[1]}")
			self.run([operation])

		operations = self.operations("rename")
		if len(operations) != 1:
			self.screen.session.open(MessageBox, _("Select one movie to rename its file."), type=MessageBox.TYPE_INFO)
			return
		operation = operations[0]
		self.screen.session.openWithCallback(renamed, VirtualKeyBoard, title=_("New movie filename (without extension)"), text=splitext(basename(operation["path"]))[0])

	def editTags(self):
		items = self.selectedItems()
		if len(items) == 1:
			service = items[0][0]
			if isMovieFolderLocked(dirname(service.getPath())):
				self.screen.session.open(MessageBox, _("This directory is locked for movie file changes."), type=MessageBox.TYPE_INFO)
			elif isfile(f"{service.getPath()}.meta"):
				self.screen.session.open(TagEditor, service=service)
			else:
				self.screen.session.open(MessageBox, _("Tags can only be edited for recordings with a .meta file."), type=MessageBox.TYPE_INFO)

	def run(self, operations):
		if not operations or self.screen is None:
			return
		providers = [name for name, (priority, provider) in movieLibrary.providers.items() if "changes" in getattr(provider, "capabilities", ())]
		job = MovieFileJob(_("Movie file operations"), operations, partial(movieOperationGuard, self.screen.session), providers)
		job_manager.AddJob(job, onSuccess=self.finished)
		self.screen.showActionFeedback(ngettext("Processing %d movie in the background", "Processing %d movies in the background", len(operations)) % len(operations))

	def finished(self, job):
		paths = movieMaintenanceState.applyChanges(job.results)
		movieListSettings.updateNewCounts()
		updateMovieResumePoints(job.results)
		if paths:
			movieLibrary.invalidate(paths)
		movieLibrary.synchronizeChanges()
		failures = [f"{basename(result['path'])}: {result.get('error') or result.get('warning')}" for result in job.results if not result.get("success") or result.get("warning")]
		if self.screen is not None:
			self.clearMarks()
			self.screen.reloadList(self.neighbor(job.results))
			# TRANSLATORS: %(done)d is the number of finished movies and %(total)d the number of movies in the job.
			self.screen.showActionFeedback(ngettext("Completed: %(done)d of %(total)d movie", "Completed: %(done)d of %(total)d movies", len(job.results)) % {"done": sum(bool(result.get("success")) for result in job.results), "total": len(job.results)})
		if failures:
			showError("\n".join(failures), timeout=10)

	def neighbor(self, results):
		# Keeps the cursor next to a movie that left the list.
		removed = {x["path"] for x in results if x.get("success") and x["action"] in ("move", "trash", "delete", "restore")}
		items = self.screen.list.list
		index = self.screen.list.getCurrentIndex()
		neighbor = None
		if 0 <= index < len(items) and items[index][0].getPath() in removed:
			neighbor = next((x[0] for x in items[index + 1:] + items[:index][::-1] if x[0].getPath() not in removed), None)
		return neighbor

	def maintenance(self, mode):
		def startMaintenance(root):
			if not root or self.screen is None:
				return
			# Copy the live resume cache on the GUI thread; the worker only receives plain data.
			from Screens import InfoBarGenerics
			resumes = {eServiceReference(reference).getPath(): list(value) for reference, value in InfoBarGenerics.resumePointCache.items()}
			job = MovieMaintenanceJob(root, mode, resumes, config.movielist.watchedPercent.value, config.movielist.maintenanceAge.value)
			movieMaintenanceState.running = True
			job_manager.AddJob(job, onSuccess=self.maintenanceScanned, onFail=self.maintenanceFailed)
			self.screen.showActionFeedback(_("Scanning movie folders in the background"))

		if movieMaintenanceState.running:
			self.screen.session.open(MessageBox, _("A movie maintenance scan is already running. Its progress is shown in Tasks."), type=MessageBox.TYPE_INFO)
			return
		root = config.movielist.last_videodir.value if self.screen.libraryActive else self.screen.current_ref.getPath()
		self.screen.session.openWithCallback(startMaintenance, MovieLocationBox, _("Select the movie folder to scan, including subfolders"), root, autoAdd=False)

	def scanCatalogue(self):
		if self.screen is None or movieMaintenanceState.catalogueRunning:
			return
		# Resolve the player's live cache after startup to avoid circular imports.
		from Screens import InfoBarGenerics
		resumes = {eServiceReference(x).getPath(): list(InfoBarGenerics.resumePointCache[x]) for x in InfoBarGenerics.resumePointCache}
		roots = list(dict.fromkeys([config.usage.default_path.value, config.movielist.last_videodir.value] + list(config.movielist.videodirs.value)))
		job = MovieCatalogueJob(roots, config.movielist.hiddenFolders.value, config.movielist.scanLinkedFolders.value, resumes)
		movieMaintenanceState.catalogueRunning = True
		job_manager.AddJob(job, onSuccess=self.catalogueScanned, onFail=self.catalogueFailed)
		self.screen.showActionFeedback(_("Updating movie folder snapshot in Tasks"))

	def catalogueFailed(self, job, task, problems):
		movieMaintenanceState.catalogueRunning = False
		return job_manager.notifyFailed(job, task, problems)

	def catalogueScanned(self, job):
		movieMaintenanceState.catalogueRunning = False
		if job.revision != movieMaintenanceState.catalogueRevision:
			if self.screen is not None:
				self.scanCatalogue()
			return  # A completed file operation must not be overwritten by an older scan.
		movieMaintenanceState.catalogueReady = True
		movieMaintenanceState.catalogue = job.items
		movieListSettings.updateNewCounts()
		for root in job.roots:
			movieMaintenanceState.update(root, {x: job.statistics[x] for x in job.statistics if x == normpath(root) or x.startswith(join(normpath(root), ""))})
		if self.screen is not None:
			self.screen.reloadList()

	def maintenanceFailed(self, job, task, problems):
		movieMaintenanceState.running = False
		return job_manager.notifyFailed(job, task, problems)

	def maintenanceScanned(self, job):
		movieMaintenanceState.running = False
		movieMaintenanceState.update(job.root, job.statistics)
		count = len(job.candidates)
		movieMaintenanceState.scan = {"mode": job.mode, "candidates": job.candidates} if job.mode != "statistics" and count else None
		if self.screen is not None:
			self.screen.reloadList()
		if job.mode == "statistics":
			message = _("Folder movie counts and sizes updated.")
		elif count:
			message = ngettext("Maintenance scan finished: %d candidate. Review it from Movie maintenance in the context menu.", "Maintenance scan finished: %d candidates. Review them from Movie maintenance in the context menu.", count) % count
		else:
			message = _("Maintenance scan finished: no candidates found.")
		showInfo(message, timeout=10)

	def reviewMaintenance(self):
		def maintenanceReviewed(candidates=None):
			if candidates and self.screen is not None:
				count = len(candidates)
				message = ngettext("Permanently delete %d selected orphaned companion file?", "Permanently delete %d selected orphaned companion files?", count) if job["mode"] == "orphans" else ngettext("Move %d selected watched movie and its companion files to the trashcan?", "Move %d selected watched movies and their companion files to the trashcan?", count)
				self.screen.session.openWithCallback(partial(self.maintenanceConfirmed, job, candidates), MessageBox, message % count, type=MessageBox.TYPE_YESNO, default=False)

		job = movieMaintenanceState.scan
		if job is not None:
			if job["candidates"]:
				self.screen.session.openWithCallback(maintenanceReviewed, MovieMaintenanceReview, job["candidates"])
			else:
				self.screen.session.open(MessageBox, _("No maintenance candidates found."), type=MessageBox.TYPE_INFO)

	def maintenanceConfirmed(self, job, candidates, answer):
		if not answer or self.screen is None:
			return
		movieMaintenanceState.scan = None
		if job["mode"] == "orphans":
			operation = MovieOrphanJob(candidates, partial(movieOperationGuard, self.screen.session))
			job_manager.AddJob(operation, onSuccess=self.orphansFinished)
		else:
			operations = []
			for candidate in candidates:
				path = candidate["path"]
				service = eServiceReference(eServiceReference.idDVB if splitext(path)[1].lower() == ".ts" else 4097, 0, path)
				operations.append(dict(candidate, action="trash", reference=service.toString()))
			self.run(operations)

	def orphansFinished(self, job):
		failures = [f"{basename(result['path'])}: {result.get('error', '')}" for result in job.results if not result["success"]]
		if failures:
			showError("\n".join(failures), timeout=10)
		else:
			showInfo(_("Orphaned companion files removed."))

	def renameMenu(self):
		choices = [(_("Edit title and description"), self.edit), (_("Rename movie file and companion files"), self.rename)]
		if movieLibrary.getProvider() is not None:
			choices.append((_("Preview series filenames"), self.renameSeries))
		self.screen.session.openWithCallback(lambda choice: choice[1]() if choice else None, ChoiceBox, title=_("Edit movie"), list=choices)

	def renameSeries(self):
		self.seriesPending = self.operations("rename")
		self.seriesProposals = []
		self.seriesSkipped = 0
		self.loadSeriesBatch()

	def loadSeriesBatch(self):
		if self.screen is None:
			return
		if self.seriesPending:
			batch = self.seriesPending[:64]
			del self.seriesPending[:64]
			self.screen.showActionFeedback(_("Preparing series filenames..."))
			self.client.request("details", {"paths": [operation["path"] for operation in batch]}, partial(self.seriesLoaded, batch))
		else:
			proposals = self.seriesProposals
			if not proposals:
				self.screen.session.open(MessageBox, _("No unambiguous series filenames are available. A series name, season and episode are required."), type=MessageBox.TYPE_INFO)
				return
			preview = "\n".join(f"{basename(operation['path'])}\n→ {basename(operation['target'])}" for operation in proposals[:20])
			preview += "\n\n" + ngettext("Rename %d movie with its companion files?", "Rename %d movies with their companion files?", len(proposals)) % len(proposals)
			if self.seriesSkipped:
				preview += " " + ngettext("%d unchanged or incomplete entry was skipped.", "%d unchanged or incomplete entries were skipped.", self.seriesSkipped) % self.seriesSkipped
			if len(proposals) > 20:
				preview += "\n" + _("The preview shows the first 20 filenames.")
			self.screen.session.openWithCallback(lambda confirmed: self.run(proposals) if confirmed else None, MessageBox, preview, type=MessageBox.TYPE_YESNO, default=False)

	def seriesLoaded(self, batch, result):
		for operation in batch:
			item = result.get("items", {}).get(operation["path"], {})
			try:
				season, episode = int(item["season"]), int(item["episode"])
				series = str(item.get("series") or "").strip()
				if not series or season < 0 or episode < 1 or item.get("pending"):
					raise ValueError("Incomplete series metadata")
				name = f"{series} - S{season:02d}E{episode:02d}"
				title = str(item.get("title") or "").strip()
				if title and title.casefold() != series.casefold():
					name += f" - {title}"
				name = sub(r'[\x00-\x1f/\\:*?"<>|]', "_", name).strip(" .")
				# Leave space for the extension and full-name companion suffixes on common filesystems.
				name = name.encode("utf-8")[:220].decode("utf-8", "ignore")
				operation["target"] = join(dirname(operation["path"]), f"{name}{splitext(operation['path'])[1]}")
				if operation["target"] == operation["path"]:
					raise ValueError("Already named")
				self.seriesProposals.append(operation)
			except (KeyError, TypeError, ValueError):
				self.seriesSkipped += 1
		self.loadSeriesBatch()

	def queueClear(self):
		moviePlayQueue.items.clear()
		moviePlayQueue.changed()
		self.screen.showActionFeedback(_("Play queue cleared"))

	def queueAdd(self):
		items = []
		for service, info, *data in self.selectedItems():
			path = service.getPath()
			if splitext(path)[1].lower() in DVD_EXTENSIONS:
				self.screen.session.open(MessageBox, _("Open DVD images individually with the DVD player. Play queues support video and audio files."), type=MessageBox.TYPE_INFO)
				return
			title = self.screen.list.movieMetadata.get(path, {}).get("title") or (info.getName(service) if info is not None else basename(path))
			items.append({"path": path, "title": title})
		moviePlayQueue.add(items)
		self.clearMarks()
		self.screen.showActionFeedback(ngettext("Play queue: %d movie (maximum 1024)", "Play queue: %d movies (maximum 1024)", len(moviePlayQueue.items)) % len(moviePlayQueue.items))

	def queueEdit(self):
		def queueSelected(choice):
			if choice and choice[1] is not None:
				def queueChanged(action):
					if action and index < len(moviePlayQueue.items):
						if action[1] == "play":
							self.queuePlay(index)
							return
						item = moviePlayQueue.items.pop(index)
						if action[1] != "remove":
							moviePlayQueue.items.insert(max(0, index - 1) if action[1] == "up" else index + 1, item)
						moviePlayQueue.changed()
						self.queueEdit()

				index = choice[1]
				choices = [(_("Remove from queue"), "remove"), (_("Move up"), "up"), (_("Move down"), "down"), (_("Play from here"), "play")]
				self.screen.session.openWithCallback(queueChanged, ChoiceBox, title=choice[0], list=choices)

		choices = [(f"{index + 1}. {item.get('title') or basename(item['path'])}", index) for index, item in enumerate(moviePlayQueue.items)]
		self.screen.session.openWithCallback(queueSelected, ChoiceBox, title=_("Edit play queue"), list=choices or [(_("The play queue is empty"), None)])

	def queuePlay(self, index=0):
		services = []
		for item in moviePlayQueue.items:
			service = eServiceReference(eServiceReference.idDVB if splitext(item["path"])[1].lower() == ".ts" else 4097, 0, item["path"])
			service.setName(item.get("title", ""))
			services.append(service)
		if services:
			self.playServices(services, index)

	def queueFile(self, saving):
		path = config.movielist.lastPlaylistPath.value
		callback = partial(self.queueFilename, saving)
		if saving:
			path = path or join(config.movielist.last_videodir.value, "playlist.m3u8")
			if not path.lower().endswith((".m3u", ".m3u8")):  # Other formats can only be loaded.
				path = f"{splitext(path)[0]}.m3u8"
			self.screen.session.openWithCallback(callback, VirtualKeyBoard, title=_("Playlist filename (.m3u or .m3u8)"), text=path)
		else:
			directory = dirname(path)
			if not directory or not isdir(directory):
				directory = config.movielist.last_videodir.value
			self.screen.session.openWithCallback(callback, PlaylistLocationBox, directory, path)

	def queueFilename(self, saving, path):
		def queueOverwrite(answer):
			if answer:
				self.queueFileStart(saving, path, True)

		if path:
			if saving and isfile(path):
				self.screen.session.openWithCallback(queueOverwrite, MessageBox, _("The playlist '%s' already exists. Do you want to replace it?") % basename(path), type=MessageBox.TYPE_YESNO, default=False)
			else:
				self.queueFileStart(saving, path)

	def queueFileStart(self, saving, path, overwrite=False):
		arguments = (path, [dict(item) for item in moviePlayQueue.items], overwrite) if saving else (path,)
		deferToThreadPool(reactor, movieLibrary.getPool(), writeMoviePlaylist if saving else readMoviePlaylist, *arguments).addBoth(self.queueFileDone, saving, path)

	def queueFileDone(self, result, saving, path=None):
		if self.screen is not None:
			if result is None or isinstance(result, list):
				if not saving:
					if not result:
						self.screen.session.open(MessageBox, _("No playable entries found in this playlist."), type=MessageBox.TYPE_INFO)
						return None
					if any(splitext(item["path"])[1].lower() not in MOVIE_EXTENSIONS | AUDIO_EXTENSIONS for item in result):
						self.screen.session.open(MessageBox, _("This playlist contains unsupported files. Play queues support video and audio files; open DVD images individually."), type=MessageBox.TYPE_INFO)
						return None
					moviePlayQueue.items.clear()
					moviePlayQueue.add(result)
				if path:
					config.movielist.lastPlaylistPath.value = path
					config.movielist.lastPlaylistPath.save()
				self.screen.showActionFeedback(_("Playlist saved") if saving else _("Playlist loaded"))
			else:
				self.screen.session.open(MessageBox, result.getErrorMessage(), type=MessageBox.TYPE_ERROR)
		return None
