# SPDX-License-Identifier: GPL-2.0-or-later

# bgturn: the version text of the start menu

import os
import GemRB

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
