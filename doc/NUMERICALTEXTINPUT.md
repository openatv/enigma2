# NumericalTextInput

Written by IanSav.

`NumericalTextInput` lets the user enter text with the number buttons, like on a phone. The code is in `lib/python/Tools/NumericalTextInput.py`.

The characters for each button come from tables. Many locales have their own table with additional letters, such as `ä` on button 2 in German. The buttons 0 and 1 contain the punctuation marks.

## Parameters

```python
NumericalTextInput(nextFunc=None, handleTimeout=True, search=False, mapping=None, mode=None)
```

| Parameter | Meaning |
|---|---|
| `nextFunc` | Function that is called when a character is complete |
| `handleTimeout` | If `True`, a character is complete one second after the last press of its button |
| `mode` | The available characters, see below |
| `mapping` | A list or tuple with ten strings, one for each button from 0 to 9. Replaces the tables of `mode`. |
| `search` | Deprecated, use `mode="Search"` |

## Methods

| Method | Meaning |
|---|---|
| `getKey(number)` | Returns the next character for a pressed button |
| `nextKey()` | Ends the current character |
| `setMode(mode)` | Changes the mode |
| `setUseableChars(text)` | Allows only the characters in the text |
| `stopTimer()` | Stops the timer. Call it when the screen closes. |

## Modes

The name of the mode is not case sensitive. An unknown mode is the same as `Default`.

### Text

| Mode | Characters |
|---|---|
| `Default` | Digits, punctuation marks and letters in upper and lower case |
| `DefaultUpper` | The same, but only upper case letters |
| `DefaultLower` | The same, but only lower case letters |
| `Search` | Digits, letters in upper and lower case, space, `%` and `_` |
| `SearchUpper` | The same, but only upper case letters |
| `SearchLower` | The same, but only lower case letters |
| `Number` | Only digits |

In the `Search` modes `%` and `_` are on button 0 and the space is on button 1.

### Hexadecimal

Each mode also exists with the suffix `Upper` or `Lower`, such as `HexUpper`, for only upper or lower case letters.

| Mode | A | B | C | D | E | F |
|---|---|---|---|---|---|---|
| `Hex` | 1 | 1 | 1 | 2 | 2 | 2 |
| `HexFast` | 1 | 2 | 3 | 4 | 5 | 6 |
| `HexFastLogical` | 0 | 1 | 2 | 3 | 4 | 5 |

The table shows the button for each letter. `HexFast` needs fewer presses than `Hex`. `HexFastLogical` continues the order of the digits, but can confuse users.
