"""Image backup must not report success for an incomplete backup (issue #4119).

The C++ part of enigma2 and most Components are replaced by mocks, so only
the Python logic of Screens/ImageBackup.py is tested.
"""
import builtins
import importlib.abc
import importlib.machinery
import os
import subprocess
import sys
from unittest import mock

import pytest

_LIB = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "..", "lib", "python"))
_REAL = ("Screens", "Screens.Screen", "Screens.MessageBox", "Screens.Standby", "Screens.ButtonSetup", "Screens.ImageBackup")
_MOCKED = ("enigma", "Components", "Tools", "Screens", "GlobalActions", "ServiceReference", "Plugins",
	"RecordTimer", "Navigation", "NavigationInstance", "skin", "keyids", "Scheduler", "StartEnigma")


class _MockFinder(importlib.abc.MetaPathFinder, importlib.abc.Loader):
	def find_spec(self, name, path, target=None):
		if name in _REAL or name.split(".")[0] not in _MOCKED:
			return None
		return importlib.machinery.ModuleSpec(name, self, is_package=True)

	def create_module(self, spec):
		module = mock.MagicMock(name=spec.name)
		module.__path__ = []
		module.__spec__ = spec
		module.__name__ = spec.name
		return module

	def exec_module(self, module):
		pass


@pytest.fixture
def e2():
	"""Import the real Screens.Standby and Screens.ButtonSetup with everything else mocked."""
	saved = dict(sys.modules)
	finder = _MockFinder()
	sys.meta_path.insert(0, finder)
	sys.path.insert(0, _LIB)
	for name in [n for n in sys.modules if n.split(".")[0] in _MOCKED]:
		del sys.modules[name]
	patches = [mock.patch.object(builtins, "_", lambda text: text, create=True),
		mock.patch.object(builtins, "ngettext", lambda single, plural, count: single if count == 1 else plural, create=True)]
	for patch in patches:
		patch.start()
	try:
		import Screens.ImageBackup as imageBackup
		yield imageBackup
	finally:
		for patch in patches:
			patch.stop()
		sys.meta_path.remove(finder)
		sys.path.remove(_LIB)
		sys.modules.clear()
		sys.modules.update(saved)


def _shell(condition):
	return subprocess.run(["sh", "-c", f"if {condition}; then echo ok; else echo failed; fi"], capture_output=True, text=True, check=True).stdout.strip()


def test_all_files_present(e2, tmp_path):
	kernel = tmp_path / "kernel.bin"
	rootfs = tmp_path / "rootfs.bin"
	kernel.write_bytes(b"k")
	rootfs.write_bytes(b"r")
	assert _shell(e2.readableFilesCondition([str(kernel), str(rootfs)])) == "ok"


def test_missing_rootfs_fails(e2, tmp_path):
	"""The Solo2 case from #4119: ubinize failed, so only the kernel dump exists."""
	kernel = tmp_path / "kernel.bin"
	kernel.write_bytes(b"k")
	assert _shell(e2.readableFilesCondition([str(kernel), str(tmp_path / "rootfs.bin")])) == "failed"


def test_missing_first_file_fails(e2, tmp_path):
	rootfs = tmp_path / "rootfs.bin"
	rootfs.write_bytes(b"r")
	assert _shell(e2.readableFilesCondition([str(tmp_path / "kernel.bin"), str(rootfs)])) == "failed"


def test_path_with_space(e2, tmp_path):
	folder = tmp_path / "my backups"
	folder.mkdir()
	kernel = folder / "kernel.bin"
	kernel.write_bytes(b"k")
	assert _shell(e2.readableFilesCondition([str(kernel)])) == "ok"


def test_no_files_fails(e2):
	assert _shell(e2.readableFilesCondition([])) == "failed"


def test_old_condition_was_wrong(tmp_path):
	"""Documents the old check: '[ -r a -a b ]' only tested 'a'."""
	kernel = tmp_path / "kernel.bin"
	kernel.write_bytes(b"k")
	old = f'[ -r "{kernel}" -a "{tmp_path / "rootfs.bin"}" ]'
	assert _shell(old) == "ok"
