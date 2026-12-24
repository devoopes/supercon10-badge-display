"""Status sources: where a place's road or train status comes from. One module per source.

Each module is the full description of its source, and is used in two places:
  - badge-config reads OPTIONS, check() and url() to turn config.yaml into firmware
  - the weather page calls parse()

firmware/sources/<name>.c is the badge's version of parse(). CONTRIBUTING.md explains how to add one.
"""
import importlib, re
from pathlib import Path

LEVELS = ("clear", "minor", "alert", "severe")  # Black, black, red, red with a heavy border.


def names():
    return sorted(p.stem for p in Path(__file__).parent.glob("*.py") if p.stem != "__init__")


def load(kind):
    if kind not in names():
        raise ValueError(f"unknown kind {kind!r}; the choices are {', '.join(names())}")
    return importlib.import_module(f"{__name__}.{kind}")


# Helpers for the modules ------------------------------------------------------------------------

def tidy(text):
    """Collapses line breaks and runs of spaces."""
    return " ".join(str(text or "").split())


def first_sentence(text):
    text = tidy(text)
    end = text.find(". ")
    return text if end < 0 else text[:end + 1]


def has_word(text, word):
    """Whole-word match, so "ICE" isn't found in "SERVICE", or "SR 14" in "SR 142"."""
    return re.search(rf"(?<![A-Za-z0-9]){re.escape(word)}(?![A-Za-z0-9])", text) is not None


def result(level, headline, texts, as_of=""):
    """What parse() returns. texts is a list, most important first."""
    assert level in LEVELS
    return {"level": level, "headline": headline, "texts": texts, "as_of": as_of}
