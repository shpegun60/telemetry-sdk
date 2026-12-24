"""The folder and the namespace a device's own name gives, in safe letters.

`Motor drive` becomes `motor_drive`. A folder with a space or a letter outside
ASCII stops make on Windows, and a namespace cannot hold either, so both take
the same name. It is made here only: every window asks this program for it.
Authors: Ruslan Kovtun (shpegun60), codexAi. SPDX-License-Identifier: MIT.
"""

import re
import unicodedata

from .naming import CPP_KEYWORDS, KEYWORDS, MACROS, SUPPORT_NAMES, validate_namespace

NO_NAME = "device_api"
# Why namespace_problem refuses a name.
REASONS = ("empty", "letters", "digit", "underscore", "cpp-word", "js-word", "taken")
LONGEST = 64

# The official Ukrainian romanisation (2010), then letters of other Cyrillic alphabets.
CYRILLIC = dict(zip("абвгґдежзиіклмнопрстуфхцчшщь",
                    "a b v h g d e zh z y i k l m n o p r s t u f kh ts ch sh shch".split() + [""]))
CYRILLIC.update({"є": "ie", "ї": "i", "й": "i", "ю": "iu", "я": "ia",
                 "ё": "yo", "ъ": "", "ы": "y", "э": "e", "ў": "u",
                 "ђ": "dj", "ј": "j", "љ": "lj", "њ": "nj", "ћ": "c", "џ": "dz",
                 "ѓ": "g", "ќ": "k", "ѕ": "dz"})
WORD_START = {"є": "ye", "ї": "yi", "й": "y", "ю": "yu", "я": "ya"}
LATIN = {"ß": "ss", "æ": "ae", "œ": "oe", "ø": "o", "đ": "d", "ð": "d", "ł": "l", "þ": "th", "ı": "i"}
APOSTROPHES = "'\u2019\u02bc`"

# Windows keeps these names for devices, whatever stands after them.
WINDOWS_NAMES = frozenset({"con", "prn", "aux", "nul"}
                          | {kind + str(n) for kind in ("com", "lpt") for n in range(1, 10)})


def _letters(name):
    """The name in a-z and 0-9; whatever has no rule becomes a gap."""
    result, inside = [], False
    text = unicodedata.normalize("NFC", name).lower()
    for index, char in enumerate(text):
        if char in APOSTROPHES:
            continue
        if char in CYRILLIC:
            plain = CYRILLIC[char] if inside else WORD_START.get(char, CYRILLIC[char])
            if char == "г" and text[index - 1:index] == "з":
                plain = "gh"
        else:
            plain = LATIN.get(char) or "".join(
                part for part in unicodedata.normalize("NFKD", char).lower()
                if part.isascii() and part.isalnum())
        inside = bool(plain) or char in CYRILLIC
        result.append(plain if inside else "_")
    return re.sub("_+", "_", "".join(result)).strip("_")


def safe_name(name):
    """Small Latin letters, digits and _, beginning with a letter, and no word that is taken."""
    result = _letters(name)
    if not result:
        return NO_NAME
    if result[0].isdigit():
        result = "device_" + result
    result = result[:LONGEST].rstrip("_")
    if (result in KEYWORDS or result in SUPPORT_NAMES or result in MACROS or result in WINDOWS_NAMES
            or result == "telemetry"):
        result += "_api"
    return result


def namespace_problem(namespace):
    """Why a namespace cannot be used, as (reason, the word it is about), or None.

    validate_namespace decides; this only says which of its rules it was.
    """
    try:
        validate_namespace(namespace)
        return None
    except ValueError:
        pass
    if not namespace:
        return "empty", ""
    if namespace == "telemetry":
        return "taken", namespace
    for part in namespace.split("::"):
        if not re.fullmatch("[A-Za-z0-9_]+", part):
            return "letters", part
        if part[0].isdigit():
            return "digit", part
        if part[0] == "_" or "__" in part:
            return "underscore", part
        if part in CPP_KEYWORDS:
            return "cpp-word", part
        if part in KEYWORDS:
            return "js-word", part
        if part in SUPPORT_NAMES or part in MACROS:
            return "taken", part
    return "letters", namespace
