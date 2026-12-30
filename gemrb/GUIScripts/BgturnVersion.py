# SPDX-License-Identifier: GPL-2.0-or-later

# bgturn: the version text of the start menu

import os
import GemRB
from GUIDefines import IE_FONT_SINGLE_LINE, IE_FONT_ALIGN_CENTER, IE_FONT_ALIGN_MIDDLE

def GetText ():
	"""For example "0.31.1 (GemRB 0.9.6)". Without the file VERSION of bgturn: "GemRB 0.9.6"."""
	engine = "GemRB " + GemRB.Version
	# scripts/build.sh puts the file into <install>. This script is in <install>/share/gemrb/GUIScripts
	folder = os.path.dirname (os.path.abspath (__file__))
	try:
		with open (os.path.join (folder, "..", "..", "..", "VERSION")) as f:
			version = f.readline ().strip ()
	except (OSError, UnicodeDecodeError):
		return engine
	return "%s (%s)" % (version, engine) if version[:1].isdigit () else engine

def AddToMenu (window, top = 453):
	"""Writes the version into the free strip of a start menu: 22 pixels from top, below the frame of the picture."""
	label = window.CreateLabel (0x0fff0000, 0, top, 640, 22, "REALMS", "", IE_FONT_SINGLE_LINE | IE_FONT_ALIGN_CENTER | IE_FONT_ALIGN_MIDDLE)
	Show (label)

def Show (label, small = False):
	"""Writes the version in the small font for it: the other fonts are too large for this long text."""
	label.SetFont ("VERSIONS" if small else "VERSION")
	if small:
		# the plate of the options window is wider than its label
		frame = label.GetFrame ()
		label.SetFrame ({'x' : frame['x'] - 8, 'y' : frame['y'], 'w' : frame['w'] + 16, 'h' : frame['h']})
	else:
		label.SetColor ({'r' : 160, 'g' : 184, 'b' : 210})
	label.SetText (GetText ())
