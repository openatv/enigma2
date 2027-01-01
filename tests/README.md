# enigma2 tests

Tests in this directory must run without a running enigma2. Tests that need the GUI
(screens, skins, plugins) belong in the `enigma2-plugin-test` repository.

| Directory | Content | Needs |
|---|---|---|
| `github/` | Checks that all XML files are valid | pytest |
| `python/` | Unit tests for Python modules in `lib/python` | pytest |
| `gdi/` | Text layout of `lib/gdi/font.cpp`, compiled for the host | g++ and development packages, see `gdi/test_rtl_alignment.py` |

Run from the root of the repository:

```bash
pytest tests/github/ tests/python/
python3 -m unittest discover -s tests/gdi -v
```

GitHub runs `github/` and `python/` for every pull request, see `.github/workflows/tests.yml`.

## Adding a Python test

- Name the file `tests/python/test_<module>.py` and import the real module from `lib/python`.
- `conftest.py` replaces the C++ module `enigma` with a mock and sets the time zone to `Europe/Berlin`.
- Test modules with their own logic, like calculations and parsers. If a test needs many mocks,
  move the logic into its own function or use a GUI test.
- When you fix a bug in such a module, add a test that fails without the fix.
