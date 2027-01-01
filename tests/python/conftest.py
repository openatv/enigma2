import builtins
import os
import sys
import time
from unittest.mock import MagicMock

# The C++ module "enigma" only exists inside a running enigma2.
sys.modules["enigma"] = MagicMock()
sys.path.append(os.path.normpath(os.path.join(os.path.dirname(__file__), "..", "..", "lib", "python")))

# enigma2 installs the translation functions as builtins.
builtins._ = lambda text: text
builtins.ngettext = lambda singular, plural, number: singular if number == 1 else plural

# The daylight saving tests need a fixed time zone.
os.environ["TZ"] = "Europe/Berlin"
time.tzset()
